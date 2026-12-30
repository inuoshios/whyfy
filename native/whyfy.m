// macOS bridge for Whyfy. Everything here is C ABI called from Blood
// (`platform.blood`); the process has no Objective-C UI code outside this file.
//
// Design:
// - AppKit menu and Location permission live on the main thread. Blood drives the
//   run loop with `wf_menu_pump`, so menu clicks never block and no Blood thread
//   touches AppKit.
// - CoreWLAN scans and `networksetup` joins run on background queues; Blood starts
//   a job, polls it, and keeps pumping the UI meanwhile.
// - Whyfy never turns Wi-Fi power on or off. Joining a saved network goes
//   through `/usr/sbin/networksetup -setairportnetwork` because CoreWLAN's
//   `associateToNetwork:password:nil` fails on password-protected saved networks.

#import <AppKit/AppKit.h>
#import <CoreLocation/CoreLocation.h>
#import <CoreWLAN/CoreWLAN.h>
#import <Foundation/Foundation.h>
#import <ServiceManagement/ServiceManagement.h>

#include <dlfcn.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define WF_SSID_CAP 64u
#define WF_BSSID_CAP 32u
#define WF_NAME_CAP 64u

static NSString *wf_nsstring(const uint8_t *bytes, uint64_t len) {
    if (bytes == NULL || len == 0 || len > (uint64_t)NSUIntegerMax) {
        return @"";
    }
    NSString *s = [[NSString alloc] initWithBytes:bytes length:(NSUInteger)len encoding:NSUTF8StringEncoding];
    return s ?: @"";
}

static int32_t wf_copy_out(const void *src, uint64_t src_len, uint8_t *out, uint64_t cap, uint64_t *out_len) {
    if (out_len != NULL) {
        *out_len = src_len;
    }
    if (src_len > cap) {
        return -1;
    }
    if (src_len > 0 && out != NULL && src != NULL) {
        memcpy(out, src, (size_t)src_len);
    }
    return 0;
}

// MARK: - App bootstrap

void wf_app_init(void) {
    @autoreleasepool {
        NSApplication *app = [NSApplication sharedApplication];
        [app setActivationPolicy:NSApplicationActivationPolicyAccessory];
        [app activateIgnoringOtherApps:YES];
    }
}

// MARK: - Location permission

@interface WFLocationDelegate : NSObject <CLLocationManagerDelegate>
@end

static CLLocationManager *g_locManager = nil;
static WFLocationDelegate *g_locDelegate = nil;
static int32_t g_locStatus = -1;

@implementation WFLocationDelegate
- (void)locationManagerDidChangeAuthorization:(CLLocationManager *)manager {
    g_locStatus = (int32_t)manager.authorizationStatus;
}
@end

void wf_location_init(void) {
    @autoreleasepool {
        if (g_locManager == nil) {
            g_locDelegate = [[WFLocationDelegate alloc] init];
            g_locManager = [[CLLocationManager alloc] init];
            g_locManager.delegate = g_locDelegate;
        }
        g_locStatus = (int32_t)g_locManager.authorizationStatus;
    }
}

void wf_location_request(void) {
    @autoreleasepool {
        if (g_locManager != nil) {
            [g_locManager requestWhenInUseAuthorization];
        }
    }
}

int32_t wf_location_status(void) {
    return g_locStatus;
}

// MARK: - CoreWLAN reads (main thread)

static CWWiFiClient *wf_main_wifi(void) {
    static CWWiFiClient *client = nil;
    if (client == nil) {
        client = [[CWWiFiClient alloc] init];
    }
    return client;
}

int32_t wf_wifi_power(void) {
    @autoreleasepool {
        CWInterface *iface = [wf_main_wifi() interface];
        if (iface == nil) {
            return -1;
        }
        return iface.powerOn ? 1 : 0;
    }
}

int32_t wf_wifi_iface(uint8_t *out, uint64_t cap) {
    @autoreleasepool {
        CWInterface *iface = [wf_main_wifi() interface];
        NSString *name = iface != nil ? iface.interfaceName : nil;
        if (name.length == 0) {
            return -1;
        }
        NSData *data = [name dataUsingEncoding:NSUTF8StringEncoding];
        if (data.length > cap) {
            return -2;
        }
        memcpy(out, data.bytes, data.length);
        return (int32_t)data.length;
    }
}

// Returns 1 connected (all outputs filled), 0 no usable SSID, negative on error.
int32_t wf_wifi_current(uint8_t *ssid, uint64_t ssid_cap, uint64_t *ssid_len,
                        uint8_t *bssid, uint64_t bssid_cap, uint64_t *bssid_len,
                        int32_t *rssi, int32_t *phy, int32_t *security, int32_t with_details) {
    @autoreleasepool {
        *ssid_len = 0;
        *bssid_len = 0;
        *rssi = 0;
        *phy = 0;
        *security = 0;
        CWInterface *iface = [wf_main_wifi() interface];
        if (iface == nil) {
            return -1;
        }
        if (!iface.powerOn) {
            return 0;
        }
        NSString *ssid_s = iface.ssid;
        if (ssid_s.length == 0 || [ssid_s isEqualToString:@"<redacted>"]) {
            return 0;
        }
        NSData *sd = [ssid_s dataUsingEncoding:NSUTF8StringEncoding];
        if (sd.length == 0 || sd.length > ssid_cap) {
            return -2;
        }
        memcpy(ssid, sd.bytes, sd.length);
        *ssid_len = sd.length;
        *rssi = (int32_t)iface.rssiValue;

        // While the popover is closed, SSID and RSSI are all the UI needs. Reading
        // the BSSID, active PHY mode and security property is noticeably more
        // expensive, so skip them until the popover is open.
        if (with_details == 0) {
            return 1;
        }
        NSString *bssid_s = iface.bssid;
        if (bssid_s.length > 0) {
            NSData *bd = [bssid_s dataUsingEncoding:NSUTF8StringEncoding];
            if (bd.length > 0 && bd.length <= bssid_cap) {
                memcpy(bssid, bd.bytes, bd.length);
                *bssid_len = bd.length;
            }
        }
        *phy = (int32_t)iface.activePHYMode;
        *security = (int32_t)iface.security;
        return 1;
    }
}

// MARK: - Async scan

typedef struct {
    uint32_t ssid_len;
    uint8_t ssid[WF_SSID_CAP];
    uint32_t bssid_len;
    uint8_t bssid[WF_BSSID_CAP];
    int32_t rssi;
    int32_t phy;
    int32_t security;
} WFNetRecord;

typedef struct {
    int32_t state; // 0 pending, 1 done, negative error
    int32_t count;
    WFNetRecord *nets;
} WFScanJob;

static int32_t wf_phy_from_supports(CWNetwork *n) {
    if ([n supportsPHYMode:kCWPHYMode11ax]) return 6;
    if ([n supportsPHYMode:kCWPHYMode11ac]) return 5;
    if ([n supportsPHYMode:kCWPHYMode11n]) return 4;
    if ([n supportsPHYMode:kCWPHYMode11g]) return 3;
    if ([n supportsPHYMode:kCWPHYMode11b]) return 2;
    if ([n supportsPHYMode:kCWPHYMode11a]) return 1;
    return 0;
}

static int32_t wf_security_from_supports(CWNetwork *n) {
    if ([n supportsSecurity:kCWSecurityWPA3Personal]) return 11;
    if ([n supportsSecurity:kCWSecurityWPA2Personal]) return 4;
    if ([n supportsSecurity:kCWSecurityWPAPersonal]) return 2;
    if ([n supportsSecurity:kCWSecurityWEP]) return 1;
    if ([n supportsSecurity:kCWSecurityOWE]) return 14;
    if ([n supportsSecurity:kCWSecurityWPA3Enterprise]) return 12;
    if ([n supportsSecurity:kCWSecurityWPA2Enterprise]) return 9;
    if ([n supportsSecurity:kCWSecurityWPAEnterprise]) return 7;
    return 0;
}

static void wf_scan_worker(WFScanJob *job) {
    @autoreleasepool {
        CWWiFiClient *client = [[CWWiFiClient alloc] init];
        CWInterface *iface = [client interface];
        if (iface == nil) {
            __atomic_store_n(&job->state, -1, __ATOMIC_RELEASE);
            return;
        }
        if (!iface.powerOn) {
            __atomic_store_n(&job->state, -2, __ATOMIC_RELEASE);
            return;
        }
        NSError *error = nil;
        NSSet<CWNetwork *> *set = [iface scanForNetworksWithSSID:nil includeHidden:NO error:&error];
        if (error != nil || set == nil) {
            __atomic_store_n(&job->state, -3, __ATOMIC_RELEASE);
            return;
        }
        size_t cap = set.count > 0 ? set.count : 1;
        WFNetRecord *records = (WFNetRecord *)calloc(cap, sizeof(WFNetRecord));
        if (records == NULL) {
            __atomic_store_n(&job->state, -4, __ATOMIC_RELEASE);
            return;
        }
        int32_t count = 0;
        for (CWNetwork *n in set) {
            NSString *s = n.ssid;
            if (s.length == 0 || [s isEqualToString:@"<redacted>"]) {
                continue;
            }
            NSData *sd = [s dataUsingEncoding:NSUTF8StringEncoding];
            if (sd.length == 0 || sd.length >= WF_SSID_CAP || count >= (int32_t)cap) {
                continue;
            }
            WFNetRecord *r = &records[count];
            r->ssid_len = (uint32_t)sd.length;
            memcpy(r->ssid, sd.bytes, sd.length);
            NSString *b = n.bssid;
            if (b.length > 0) {
                NSData *bd = [b dataUsingEncoding:NSUTF8StringEncoding];
                if (bd.length > 0 && bd.length < WF_BSSID_CAP) {
                    r->bssid_len = (uint32_t)bd.length;
                    memcpy(r->bssid, bd.bytes, bd.length);
                }
            }
            r->rssi = (int32_t)n.rssiValue;
            r->phy = wf_phy_from_supports(n);
            r->security = wf_security_from_supports(n);
            count++;
        }
        job->nets = records;
        job->count = count;
        __atomic_store_n(&job->state, 1, __ATOMIC_RELEASE);
    }
}

uint64_t wf_scan_start(void) {
    WFScanJob *job = (WFScanJob *)calloc(1, sizeof(WFScanJob));
    if (job == NULL) {
        return 0;
    }
    __atomic_store_n(&job->state, 0, __ATOMIC_RELAXED);
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        wf_scan_worker(job);
    });
    return (uint64_t)(uintptr_t)job;
}

int32_t wf_scan_poll(uint64_t handle) {
    WFScanJob *job = (WFScanJob *)(uintptr_t)handle;
    if (job == NULL) {
        return -100;
    }
    return __atomic_load_n(&job->state, __ATOMIC_ACQUIRE);
}

int32_t wf_scan_count(uint64_t handle) {
    WFScanJob *job = (WFScanJob *)(uintptr_t)handle;
    if (job == NULL || __atomic_load_n(&job->state, __ATOMIC_ACQUIRE) != 1) {
        return 0;
    }
    return job->count;
}

int32_t wf_scan_at(uint64_t handle, int32_t idx,
                   uint8_t *ssid, uint64_t ssid_cap, uint64_t *ssid_len,
                   uint8_t *bssid, uint64_t bssid_cap, uint64_t *bssid_len,
                   int32_t *rssi, int32_t *phy, int32_t *security) {
    WFScanJob *job = (WFScanJob *)(uintptr_t)handle;
    *ssid_len = 0;
    *bssid_len = 0;
    *rssi = 0;
    *phy = 0;
    *security = 0;
    if (job == NULL || idx < 0 || idx >= job->count) {
        return -1;
    }
    WFNetRecord *r = &job->nets[idx];
    if (r->ssid_len > ssid_cap) {
        return -2;
    }
    memcpy(ssid, r->ssid, r->ssid_len);
    *ssid_len = r->ssid_len;
    if (r->bssid_len > 0 && r->bssid_len <= bssid_cap) {
        memcpy(bssid, r->bssid, r->bssid_len);
        *bssid_len = r->bssid_len;
    }
    *rssi = r->rssi;
    *phy = r->phy;
    *security = r->security;
    return 0;
}

void wf_scan_release(uint64_t handle) {
    WFScanJob *job = (WFScanJob *)(uintptr_t)handle;
    if (job == NULL) {
        return;
    }
    free(job->nets);
    free(job);
}

// MARK: - Async join (saved networks)
//
// On macOS 26/27, networksetup -setairportnetwork and CoreWLAN's
// associateToNetwork:password:nil both fail with -3900 for saved WPA networks: the
// password lives in the System keychain and only airportd may read it. The working
// path is the private CoreWiFi framework the system Wi-Fi UI uses: it hands airportd a
// scan result plus the saved profile and lets airportd supply the stored credential.
// Every private selector is feature-checked, and networksetup stays as a fallback for
// systems without that framework (it works on older macOS releases).

@interface NSObject (WFCoreWiFiSPI)
- (NSInteger)serviceType;
- (id)coreWiFiScanResult;
- (id)coreWiFiNetworkProfile;
- (id)scanRecord;
- (NSData *)SSID;
- (BOOL)isSystemMode;
- (BOOL)isPSK;
- (BOOL)associateWithParameters:(id)parameters error:(NSError **)error;
- (void)setScanResult:(id)result;
- (void)setKnownNetworkProfile:(id)profile;
- (void)setPassword:(NSString *)password;
@end

typedef struct {
    int32_t state;  // 0 pending, 1 success, negative failure
    int32_t detail; // NSError code, or why the private path was skipped/failed
    uint32_t ssid_len;
    uint8_t ssid[WF_SSID_CAP];
} WFJoinJob;

static bool wf_responds(id object, SEL selector) {
    return object != nil && [object respondsToSelector:selector];
}

// Returns 1 when connected, negative otherwise:
// -10 CoreWiFi API unavailable, -11 no matching saved PSK profile,
// -12 target not in directed scan, -13 airportd rejected the request,
// -14 accepted but interface did not connect in time.
static int32_t wf_join_private(NSString *target, NSData *targetData, CWInterface *iface, int32_t *detail) {
    if (dlopen("/System/Library/PrivateFrameworks/CoreWiFi.framework/CoreWiFi", RTLD_NOW) == NULL) {
        return -10;
    }
    id corewifi = nil;
    @try {
        corewifi = [iface valueForKey:@"corewifi"];
    } @catch (NSException *exception) {
        corewifi = nil;
    }
    if (!wf_responds(corewifi, @selector(serviceType)) ||
        !wf_responds(corewifi, @selector(associateWithParameters:error:)) ||
        [corewifi serviceType] != 5) {
        return -10;
    }
    CWConfiguration *configuration = iface.configuration;
    if (configuration == nil) {
        return -10;
    }
    NSError *error = nil;
    NSSet<CWNetwork *> *scanned = [iface scanForNetworksWithName:target error:&error];
    if (scanned == nil) {
        *detail = (int32_t)(error != nil ? error.code : 0);
        return -12;
    }

    // Pick the strongest visible BSSID whose raw SSID and security match exactly one
    // saved, system-mode, personal (PSK) profile. Never invent a profile.
    CWNetwork *chosen = nil;
    id chosenScan = nil;
    id chosenProfile = nil;
    for (CWNetwork *network in scanned) {
        if (network.ssidData == nil || ![network.ssidData isEqual:targetData]) {
            continue;
        }
        if (!wf_responds(network, @selector(coreWiFiScanResult))) {
            continue;
        }
        id scan = [network coreWiFiScanResult];
        if (scan == nil ||
            !wf_responds(scan, @selector(isPSK)) || ![scan isPSK] ||
            !wf_responds(scan, @selector(scanRecord)) || [scan scanRecord] == nil) {
            continue;
        }
        NSMutableArray<CWNetworkProfile *> *matches = [NSMutableArray array];
        for (CWNetworkProfile *profile in configuration.networkProfiles) {
            if (profile.ssidData != nil &&
                [profile.ssidData isEqual:network.ssidData] &&
                [network supportsSecurity:profile.security]) {
                [matches addObject:profile];
            }
        }
        if (matches.count != 1) {
            continue;
        }
        CWNetworkProfile *matched = matches.firstObject;
        if (!wf_responds(matched, @selector(coreWiFiNetworkProfile))) {
            continue;
        }
        id saved = [matched coreWiFiNetworkProfile];
        if (saved == nil ||
            !wf_responds(saved, @selector(isSystemMode)) || ![saved isSystemMode] ||
            !wf_responds(saved, @selector(isPSK)) || ![saved isPSK] ||
            !wf_responds(saved, @selector(SSID)) || [saved SSID] == nil ||
            ![[saved SSID] isEqual:targetData]) {
            continue;
        }
        if (chosen == nil || network.rssiValue > chosen.rssiValue) {
            chosen = network;
            chosenScan = scan;
            chosenProfile = saved;
        }
    }
    if (chosen == nil) {
        return -11;
    }

    Class paramsClass = NSClassFromString(@"CWFAssocParameters");
    if (paramsClass == Nil) {
        return -10;
    }
    id parameters = [[paramsClass alloc] init];
    if (!wf_responds(parameters, @selector(setScanResult:)) ||
        !wf_responds(parameters, @selector(setKnownNetworkProfile:)) ||
        !wf_responds(parameters, @selector(setPassword:))) {
        return -10;
    }
    [parameters setScanResult:chosenScan];
    [parameters setKnownNetworkProfile:chosenProfile];
    [parameters setPassword:nil];

    error = nil;
    BOOL accepted = [corewifi associateWithParameters:parameters error:&error];
    if (!accepted || error != nil) {
        *detail = (int32_t)(error != nil ? error.code : 0);
        return -13;
    }
    NSDate *deadline = [NSDate dateWithTimeIntervalSinceNow:10.0];
    while (true) {
        CWInterface *fresh = [[[CWWiFiClient alloc] init] interface];
        if (fresh.ssidData != nil && [fresh.ssidData isEqual:targetData]) {
            return 1;
        }
        if ([deadline timeIntervalSinceNow] <= 0.0) {
            break;
        }
        [NSThread sleepForTimeInterval:0.25];
    }
    return -14;
}

// Fallback for systems without CoreWiFi: returns 1, or -23 (rejected / unavailable) / -24 (no connection).
static int32_t wf_join_fallback(NSString *target, NSData *targetData, CWInterface *iface) {
    NSString *dev = iface.interfaceName.length > 0 ? iface.interfaceName : @"en0";
    NSTask *task = [[NSTask alloc] init];
    task.executableURL = [NSURL fileURLWithPath:@"/usr/sbin/networksetup"];
    task.arguments = @[ @"-setairportnetwork", dev, target ];
    NSPipe *outPipe = [NSPipe pipe];
    NSPipe *errPipe = [NSPipe pipe];
    task.standardOutput = outPipe;
    task.standardError = errPipe;
    NSError *launchError = nil;
    if (![task launchAndReturnError:&launchError]) {
        return -23;
    }
    NSData *outData = [[outPipe fileHandleForReading] readDataToEndOfFile];
    NSData *errData = [[errPipe fileHandleForReading] readDataToEndOfFile];
    [task waitUntilExit];
    int32_t exitStatus = (int32_t)task.terminationStatus;
    NSString *outText = [[NSString alloc] initWithData:outData encoding:NSUTF8StringEncoding] ?: @"";
    NSString *errText = [[NSString alloc] initWithData:errData encoding:NSUTF8StringEncoding] ?: @"";
    NSString *combined = [outText stringByAppendingString:errText];
    if (exitStatus != 0 ||
        [combined rangeOfString:@"Failed to join"].location != NSNotFound ||
        [combined rangeOfString:@"Error:"].location != NSNotFound ||
        [combined rangeOfString:@"Could not"].location != NSNotFound) {
        return -23;
    }
    NSDate *deadline = [NSDate dateWithTimeIntervalSinceNow:10.0];
    while (true) {
        CWInterface *fresh = [[[CWWiFiClient alloc] init] interface];
        if (fresh.ssidData != nil && [fresh.ssidData isEqual:targetData]) {
            return 1;
        }
        if ([deadline timeIntervalSinceNow] <= 0.0) {
            break;
        }
        [NSThread sleepForTimeInterval:0.25];
    }
    return -24;
}

static void wf_join_worker(WFJoinJob *job) {
    @autoreleasepool {
        NSString *target = [[NSString alloc] initWithBytes:job->ssid
                                                    length:job->ssid_len
                                                  encoding:NSUTF8StringEncoding];
        NSData *targetData = [target dataUsingEncoding:NSUTF8StringEncoding];
        if (target.length == 0 || targetData.length == 0) {
            __atomic_store_n(&job->state, -1, __ATOMIC_RELEASE);
            return;
        }
        CWWiFiClient *client = [[CWWiFiClient alloc] init];
        CWInterface *iface = [client interface];
        if (iface == nil) {
            __atomic_store_n(&job->state, -1, __ATOMIC_RELEASE);
            return;
        }
        if (!iface.powerOn) {
            __atomic_store_n(&job->state, -2, __ATOMIC_RELEASE);
            return;
        }

        int32_t detail = 0;
        int32_t result = wf_join_private(target, targetData, iface, &detail);
        // If the private route is unavailable or has no saved PSK profile (for example an
        // open network on an older macOS), still give networksetup a chance. If that also
        // fails, keep the private failure code in `detail` for the log.
        if (result == -10 || result == -11 || result == -13) {
            int32_t private_result = result;
            int32_t fallback = wf_join_fallback(target, targetData, iface);
            if (fallback == 1) {
                result = 1;
                detail = 0;
            } else {
                result = fallback;
                detail = private_result;
            }
        }
        job->detail = detail;
        __atomic_store_n(&job->state, result, __ATOMIC_RELEASE);
    }
}

uint64_t wf_join_start(const uint8_t *ssid, uint64_t len) {
    if (ssid == NULL || len == 0 || len >= WF_SSID_CAP) {
        return 0;
    }
    WFJoinJob *job = (WFJoinJob *)calloc(1, sizeof(WFJoinJob));
    if (job == NULL) {
        return 0;
    }
    job->ssid_len = (uint32_t)len;
    memcpy(job->ssid, ssid, (size_t)len);
    __atomic_store_n(&job->state, 0, __ATOMIC_RELAXED);
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        wf_join_worker(job);
    });
    return (uint64_t)(uintptr_t)job;
}

int32_t wf_join_poll(uint64_t handle) {
    WFJoinJob *job = (WFJoinJob *)(uintptr_t)handle;
    if (job == NULL) {
        return -100;
    }
    return __atomic_load_n(&job->state, __ATOMIC_ACQUIRE);
}

int32_t wf_join_detail(uint64_t handle) {
    WFJoinJob *job = (WFJoinJob *)(uintptr_t)handle;
    if (job == NULL) {
        return 0;
    }
    return job->detail;
}

void wf_join_release(uint64_t handle) {
    WFJoinJob *job = (WFJoinJob *)(uintptr_t)handle;
    if (job != NULL) {
        free(job);
    }
}

// MARK: - Saved networks

static NSArray<NSString *> *g_preferred = nil;

// Runs networksetup synchronously and caches the list; returns its count, or negative on failure.
int32_t wf_preferred_refresh(void) {
    @autoreleasepool {
        CWInterface *iface = [wf_main_wifi() interface];
        NSString *dev = iface.interfaceName.length > 0 ? iface.interfaceName : @"en0";
        NSTask *task = [[NSTask alloc] init];
        task.executableURL = [NSURL fileURLWithPath:@"/usr/sbin/networksetup"];
        task.arguments = @[ @"-listpreferredwirelessnetworks", dev ];
        NSPipe *outPipe = [NSPipe pipe];
        NSPipe *errPipe = [NSPipe pipe];
        task.standardOutput = outPipe;
        task.standardError = errPipe;
        NSError *launchError = nil;
        if (![task launchAndReturnError:&launchError]) {
            g_preferred = @[];
            return -2;
        }
        NSData *data = [[outPipe fileHandleForReading] readDataToEndOfFile];
        [[errPipe fileHandleForReading] readDataToEndOfFile];
        [task waitUntilExit];
        if (task.terminationStatus != 0) {
            g_preferred = @[];
            return -3;
        }
        NSString *out = [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding] ?: @"";
        NSMutableArray<NSString *> *names = [NSMutableArray array];
        NSArray<NSString *> *lines = [out componentsSeparatedByString:@"\n"];
        for (NSUInteger i = 1; i < lines.count; i++) {
            NSString *line = [lines[i] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
            if (line.length > 0) {
                [names addObject:line];
            }
        }
        g_preferred = names;
        return (int32_t)names.count;
    }
}

int32_t wf_preferred_count(void) {
    return g_preferred != nil ? (int32_t)g_preferred.count : 0;
}

int32_t wf_preferred_at(int32_t idx, uint8_t *out, uint64_t cap, uint64_t *out_len) {
    *out_len = 0;
    if (g_preferred == nil || idx < 0 || (NSUInteger)idx >= g_preferred.count) {
        return -1;
    }
    NSData *data = [g_preferred[(NSUInteger)idx] dataUsingEncoding:NSUTF8StringEncoding];
    return wf_copy_out(data.bytes, data.length, out, cap, out_len);
}

// MARK: - Logs, settings, login item

void wf_log_append(const uint8_t *path, uint64_t path_len, const uint8_t *line, uint64_t line_len) {
    @autoreleasepool {
        NSString *p = wf_nsstring(path, path_len);
        NSString *msg = wf_nsstring(line, line_len);
        if (p.length == 0) {
            return;
        }
        static NSDateFormatter *formatter = nil;
        if (formatter == nil) {
            formatter = [[NSDateFormatter alloc] init];
            formatter.locale = [NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"];
            formatter.dateFormat = @"yyyy-MM-dd HH:mm:ss";
        }
        NSString *entry = [NSString stringWithFormat:@"%@ %@\n", [formatter stringFromDate:[NSDate date]], msg];
        NSData *data = [entry dataUsingEncoding:NSUTF8StringEncoding];
        NSFileManager *fm = [NSFileManager defaultManager];
        NSString *parent = [p stringByDeletingLastPathComponent];
        if (parent.length > 0 && ![fm fileExistsAtPath:parent]) {
            [fm createDirectoryAtPath:parent withIntermediateDirectories:YES attributes:nil error:nil];
        }
        if (![fm fileExistsAtPath:p]) {
            [fm createFileAtPath:p contents:nil attributes:nil];
        }
        NSFileHandle *fh = [NSFileHandle fileHandleForWritingAtPath:p];
        if (fh == nil) {
            return;
        }
        @try {
            [fh seekToEndOfFile];
            [fh writeData:data];
        } @catch (NSException *exception) {
            // Logging must never take the app down.
        } @finally {
            [fh closeFile];
        }
    }
}

int32_t wf_open_logs(const uint8_t *path, uint64_t len) {
    @autoreleasepool {
        NSString *p = wf_nsstring(path, len);
        if (p.length == 0) {
            return -1;
        }
        NSFileManager *fm = [NSFileManager defaultManager];
        if (![fm fileExistsAtPath:p]) {
            [fm createFileAtPath:p contents:nil attributes:nil];
        }
        NSWorkspace *ws = [NSWorkspace sharedWorkspace];
        BOOL ok = [ws openFile:p withApplication:@"Console"];
        if (!ok) {
            ok = [ws openURL:[NSURL fileURLWithPath:p]];
        }
        return ok ? 0 : -1;
    }
}

int32_t wf_open_location_settings(void) {
    @autoreleasepool {
        NSURL *url = [NSURL URLWithString:@"x-apple.systempreferences:com.apple.preference.security?Privacy_LocationServices"];
        if (url == nil) {
            return -1;
        }
        return [[NSWorkspace sharedWorkspace] openURL:url] ? 0 : -1;
    }
}

// SMAppService status values: 0 not registered, 1 enabled, 2 requires approval, 3 not found.
int32_t wf_login_item_status(void) {
    if (@available(macOS 13.0, *)) {
        return (int32_t)[[SMAppService mainAppService] status];
    }
    return -1;
}

int32_t wf_login_item_set(int32_t on) {
    if (@available(macOS 13.0, *)) {
        NSError *error = nil;
        BOOL ok;
        if (on != 0) {
            ok = [[SMAppService mainAppService] registerAndReturnError:&error];
        } else {
            ok = [[SMAppService mainAppService] unregisterAndReturnError:&error];
        }
        return ok ? 0 : (int32_t)(error != nil ? error.code : -1);
    }
    return -1;
}

// MARK: - Process helpers

int32_t wf_single_instance(void) {
    @autoreleasepool {
        NSString *bundle_id = [[NSBundle mainBundle] bundleIdentifier];
        if (bundle_id.length == 0) {
            return 1;
        }
        pid_t me = getpid();
        for (NSRunningApplication *app in [NSRunningApplication runningApplicationsWithBundleIdentifier:bundle_id]) {
            if (app.processIdentifier != me) {
                return 0;
            }
        }
        return 1;
    }
}

int32_t wf_process_id(void) {
    return (int32_t)getpid();
}
