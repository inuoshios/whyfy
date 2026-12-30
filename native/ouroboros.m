// macOS bridge for Ouroboros. Everything here is C ABI called from Blood
// (`platform.blood`); the process has no Objective-C UI code outside this file.
//
// Design:
// - AppKit menu and Location permission live on the main thread. Blood drives the
//   run loop with `ob_menu_pump`, so menu clicks never block and no Blood thread
//   touches AppKit.
// - CoreWLAN scans and `networksetup` joins run on background queues; Blood starts
//   a job, polls it, and keeps pumping the UI meanwhile.
// - Ouroboros never turns Wi-Fi power on or off. Joining a saved network goes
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

// Click bits returned by ob_menu_take_clicks(); keep in sync with platform.blood.
enum {
    OB_CLICK_AUTO = 1u << 0,
    OB_CLICK_SCAN = 1u << 1,
    OB_CLICK_RECONNECT = 1u << 2,
    OB_CLICK_LOGS = 1u << 3,
    OB_CLICK_LOCATION_SETTINGS = 1u << 4,
    OB_CLICK_QUIT = 1u << 5,
    OB_CLICK_LOGIN = 1u << 6,
};

#define OB_SSID_CAP 64u
#define OB_BSSID_CAP 32u
#define OB_NAME_CAP 64u

static NSString *ob_nsstring(const uint8_t *bytes, uint64_t len) {
    if (bytes == NULL || len == 0 || len > (uint64_t)NSUIntegerMax) {
        return @"";
    }
    NSString *s = [[NSString alloc] initWithBytes:bytes length:(NSUInteger)len encoding:NSUTF8StringEncoding];
    return s ?: @"";
}

static int32_t ob_copy_out(const void *src, uint64_t src_len, uint8_t *out, uint64_t cap, uint64_t *out_len) {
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

// MARK: - Menu bar

@interface OBTarget : NSObject
@property(nonatomic, assign) uint32_t clicks;
- (void)onItem:(NSMenuItem *)sender;
@end

@implementation OBTarget
- (void)onItem:(NSMenuItem *)sender {
    self.clicks |= (uint32_t)sender.tag;
}
@end

static OBTarget *g_target = nil;
static NSStatusItem *g_statusItem = nil;
static NSMenuItem *g_statusLine = nil;
static NSMenuItem *g_signalLine = nil;
static NSMenuItem *g_autoLine = nil;
static NSMenuItem *g_loginLine = nil;
static NSMenuItem *g_locLine = nil;

void ob_app_init(void) {
    @autoreleasepool {
        NSApplication *app = [NSApplication sharedApplication];
        [app setActivationPolicy:NSApplicationActivationPolicyAccessory];
        [app activateIgnoringOtherApps:YES];
        if (g_target == nil) {
            g_target = [[OBTarget alloc] init];
        }
    }
}

static NSMenuItem *ob_static_item(NSMenu *menu, NSString *title) {
    NSMenuItem *item = [[NSMenuItem alloc] initWithTitle:title action:nil keyEquivalent:@""];
    item.enabled = NO;
    [menu addItem:item];
    return item;
}

static NSMenuItem *ob_action_item(NSMenu *menu, NSString *title, uint32_t tag) {
    NSMenuItem *item = [[NSMenuItem alloc] initWithTitle:title action:@selector(onItem:) keyEquivalent:@""];
    item.target = g_target;
    item.tag = (NSInteger)tag;
    item.enabled = YES;
    [menu addItem:item];
    return item;
}

void ob_menu_create(void) {
    @autoreleasepool {
        if (g_statusItem != nil) {
            return;
        }
        if (g_target == nil) {
            g_target = [[OBTarget alloc] init];
        }
        g_statusItem = [[NSStatusBar systemStatusBar] statusItemWithLength:NSVariableStatusItemLength];
        g_statusItem.button.title = @"∞ WiFi";
        g_statusItem.button.toolTip = @"Ouroboros is watching your WiFi";

        NSMenu *menu = [[NSMenu alloc] initWithTitle:@"Ouroboros"];
        menu.autoenablesItems = NO;
        g_statusLine = ob_static_item(menu, @"warming up...");
        g_signalLine = ob_static_item(menu, @"finding the best signal");
        [menu addItem:[NSMenuItem separatorItem]];
        g_autoLine = ob_action_item(menu, @"Auto switch: on", OB_CLICK_AUTO);
        g_autoLine.state = NSControlStateValueOn;
        (void)ob_action_item(menu, @"Scan now", OB_CLICK_SCAN);
        (void)ob_action_item(menu, @"Reconnect to best", OB_CLICK_RECONNECT);
        (void)ob_action_item(menu, @"Open logs", OB_CLICK_LOGS);
        g_loginLine = ob_action_item(menu, @"Start at login", OB_CLICK_LOGIN);
        g_loginLine.state = NSControlStateValueOff;
        g_locLine = ob_action_item(menu, @"Location Settings…", OB_CLICK_LOCATION_SETTINGS);
        g_locLine.hidden = YES;
        [menu addItem:[NSMenuItem separatorItem]];
        (void)ob_action_item(menu, @"Quit", OB_CLICK_QUIT);
        g_statusItem.menu = menu;
    }
}

void ob_menu_pump(double seconds) {
    @autoreleasepool {
        if (seconds <= 0.0) {
            return;
        }
        NSDate *limit = [NSDate dateWithTimeIntervalSinceNow:seconds];
        [[NSRunLoop currentRunLoop] runMode:NSDefaultRunLoopMode beforeDate:limit];
    }
}

uint32_t ob_menu_take_clicks(void) {
    uint32_t clicks = g_target != nil ? g_target.clicks : 0u;
    if (g_target != nil) {
        g_target.clicks = 0u;
    }
    return clicks;
}

void ob_menu_set_title(const uint8_t *text, uint64_t len) {
    @autoreleasepool {
        if (g_statusItem == nil) {
            return;
        }
        NSString *s = ob_nsstring(text, len);
        g_statusItem.button.title = s;
        g_statusItem.button.toolTip = [NSString stringWithFormat:@"Ouroboros: %@", s];
    }
}

void ob_menu_set_status(const uint8_t *text, uint64_t len) {
    @autoreleasepool {
        if (g_statusLine != nil) {
            g_statusLine.title = ob_nsstring(text, len);
        }
    }
}

void ob_menu_set_signal(const uint8_t *text, uint64_t len) {
    @autoreleasepool {
        if (g_signalLine != nil) {
            g_signalLine.title = ob_nsstring(text, len);
        }
    }
}

void ob_menu_set_auto(const uint8_t *text, uint64_t len, int32_t checked) {
    @autoreleasepool {
        if (g_autoLine != nil) {
            g_autoLine.title = ob_nsstring(text, len);
            g_autoLine.state = checked != 0 ? NSControlStateValueOn : NSControlStateValueOff;
        }
    }
}

void ob_menu_set_login(int32_t checked) {
    @autoreleasepool {
        if (g_loginLine != nil) {
            g_loginLine.state = checked != 0 ? NSControlStateValueOn : NSControlStateValueOff;
        }
    }
}

void ob_menu_set_loc_visible(int32_t visible) {
    @autoreleasepool {
        if (g_locLine != nil) {
            g_locLine.hidden = visible == 0 ? YES : NO;
        }
    }
}

// MARK: - Location permission

@interface OBLocationDelegate : NSObject <CLLocationManagerDelegate>
@end

static CLLocationManager *g_locManager = nil;
static OBLocationDelegate *g_locDelegate = nil;
static int32_t g_locStatus = -1;

@implementation OBLocationDelegate
- (void)locationManagerDidChangeAuthorization:(CLLocationManager *)manager {
    g_locStatus = (int32_t)manager.authorizationStatus;
}
@end

void ob_location_init(void) {
    @autoreleasepool {
        if (g_locManager == nil) {
            g_locDelegate = [[OBLocationDelegate alloc] init];
            g_locManager = [[CLLocationManager alloc] init];
            g_locManager.delegate = g_locDelegate;
        }
        g_locStatus = (int32_t)g_locManager.authorizationStatus;
    }
}

void ob_location_request(void) {
    @autoreleasepool {
        if (g_locManager != nil) {
            [g_locManager requestWhenInUseAuthorization];
        }
    }
}

int32_t ob_location_status(void) {
    return g_locStatus;
}

// MARK: - CoreWLAN reads (main thread)

static CWWiFiClient *ob_main_wifi(void) {
    static CWWiFiClient *client = nil;
    if (client == nil) {
        client = [[CWWiFiClient alloc] init];
    }
    return client;
}

int32_t ob_wifi_power(void) {
    @autoreleasepool {
        CWInterface *iface = [ob_main_wifi() interface];
        if (iface == nil) {
            return -1;
        }
        return iface.powerOn ? 1 : 0;
    }
}

int32_t ob_wifi_iface(uint8_t *out, uint64_t cap) {
    @autoreleasepool {
        CWInterface *iface = [ob_main_wifi() interface];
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
int32_t ob_wifi_current(uint8_t *ssid, uint64_t ssid_cap, uint64_t *ssid_len,
                        uint8_t *bssid, uint64_t bssid_cap, uint64_t *bssid_len,
                        int32_t *rssi, int32_t *phy, int32_t *security) {
    @autoreleasepool {
        *ssid_len = 0;
        *bssid_len = 0;
        *rssi = 0;
        *phy = 0;
        *security = 0;
        CWInterface *iface = [ob_main_wifi() interface];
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

        NSString *bssid_s = iface.bssid;
        if (bssid_s.length > 0) {
            NSData *bd = [bssid_s dataUsingEncoding:NSUTF8StringEncoding];
            if (bd.length > 0 && bd.length <= bssid_cap) {
                memcpy(bssid, bd.bytes, bd.length);
                *bssid_len = bd.length;
            }
        }
        *rssi = (int32_t)iface.rssiValue;
        *phy = (int32_t)iface.activePHYMode;
        *security = (int32_t)iface.security;
        return 1;
    }
}

// MARK: - Async scan

typedef struct {
    uint32_t ssid_len;
    uint8_t ssid[OB_SSID_CAP];
    uint32_t bssid_len;
    uint8_t bssid[OB_BSSID_CAP];
    int32_t rssi;
    int32_t phy;
    int32_t security;
} OBNetRecord;

typedef struct {
    int32_t state; // 0 pending, 1 done, negative error
    int32_t count;
    OBNetRecord *nets;
} OBScanJob;

static int32_t ob_phy_from_supports(CWNetwork *n) {
    if ([n supportsPHYMode:kCWPHYMode11ax]) return 6;
    if ([n supportsPHYMode:kCWPHYMode11ac]) return 5;
    if ([n supportsPHYMode:kCWPHYMode11n]) return 4;
    if ([n supportsPHYMode:kCWPHYMode11g]) return 3;
    if ([n supportsPHYMode:kCWPHYMode11b]) return 2;
    if ([n supportsPHYMode:kCWPHYMode11a]) return 1;
    return 0;
}

static int32_t ob_security_from_supports(CWNetwork *n) {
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

static void ob_scan_worker(OBScanJob *job) {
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
        OBNetRecord *records = (OBNetRecord *)calloc(cap, sizeof(OBNetRecord));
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
            if (sd.length == 0 || sd.length >= OB_SSID_CAP || count >= (int32_t)cap) {
                continue;
            }
            OBNetRecord *r = &records[count];
            r->ssid_len = (uint32_t)sd.length;
            memcpy(r->ssid, sd.bytes, sd.length);
            NSString *b = n.bssid;
            if (b.length > 0) {
                NSData *bd = [b dataUsingEncoding:NSUTF8StringEncoding];
                if (bd.length > 0 && bd.length < OB_BSSID_CAP) {
                    r->bssid_len = (uint32_t)bd.length;
                    memcpy(r->bssid, bd.bytes, bd.length);
                }
            }
            r->rssi = (int32_t)n.rssiValue;
            r->phy = ob_phy_from_supports(n);
            r->security = ob_security_from_supports(n);
            count++;
        }
        job->nets = records;
        job->count = count;
        __atomic_store_n(&job->state, 1, __ATOMIC_RELEASE);
    }
}

uint64_t ob_scan_start(void) {
    OBScanJob *job = (OBScanJob *)calloc(1, sizeof(OBScanJob));
    if (job == NULL) {
        return 0;
    }
    __atomic_store_n(&job->state, 0, __ATOMIC_RELAXED);
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        ob_scan_worker(job);
    });
    return (uint64_t)(uintptr_t)job;
}

int32_t ob_scan_poll(uint64_t handle) {
    OBScanJob *job = (OBScanJob *)(uintptr_t)handle;
    if (job == NULL) {
        return -100;
    }
    return __atomic_load_n(&job->state, __ATOMIC_ACQUIRE);
}

int32_t ob_scan_count(uint64_t handle) {
    OBScanJob *job = (OBScanJob *)(uintptr_t)handle;
    if (job == NULL || __atomic_load_n(&job->state, __ATOMIC_ACQUIRE) != 1) {
        return 0;
    }
    return job->count;
}

int32_t ob_scan_at(uint64_t handle, int32_t idx,
                   uint8_t *ssid, uint64_t ssid_cap, uint64_t *ssid_len,
                   uint8_t *bssid, uint64_t bssid_cap, uint64_t *bssid_len,
                   int32_t *rssi, int32_t *phy, int32_t *security) {
    OBScanJob *job = (OBScanJob *)(uintptr_t)handle;
    *ssid_len = 0;
    *bssid_len = 0;
    *rssi = 0;
    *phy = 0;
    *security = 0;
    if (job == NULL || idx < 0 || idx >= job->count) {
        return -1;
    }
    OBNetRecord *r = &job->nets[idx];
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

void ob_scan_release(uint64_t handle) {
    OBScanJob *job = (OBScanJob *)(uintptr_t)handle;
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

@interface NSObject (OBCoreWiFiSPI)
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
    uint8_t ssid[OB_SSID_CAP];
} OBJoinJob;

static bool ob_responds(id object, SEL selector) {
    return object != nil && [object respondsToSelector:selector];
}

// Returns 1 when connected, negative otherwise:
// -10 CoreWiFi API unavailable, -11 no matching saved PSK profile,
// -12 target not in directed scan, -13 airportd rejected the request,
// -14 accepted but interface did not connect in time.
static int32_t ob_join_private(NSString *target, NSData *targetData, CWInterface *iface, int32_t *detail) {
    if (dlopen("/System/Library/PrivateFrameworks/CoreWiFi.framework/CoreWiFi", RTLD_NOW) == NULL) {
        return -10;
    }
    id corewifi = nil;
    @try {
        corewifi = [iface valueForKey:@"corewifi"];
    } @catch (NSException *exception) {
        corewifi = nil;
    }
    if (!ob_responds(corewifi, @selector(serviceType)) ||
        !ob_responds(corewifi, @selector(associateWithParameters:error:)) ||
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
        if (!ob_responds(network, @selector(coreWiFiScanResult))) {
            continue;
        }
        id scan = [network coreWiFiScanResult];
        if (scan == nil ||
            !ob_responds(scan, @selector(isPSK)) || ![scan isPSK] ||
            !ob_responds(scan, @selector(scanRecord)) || [scan scanRecord] == nil) {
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
        if (!ob_responds(matched, @selector(coreWiFiNetworkProfile))) {
            continue;
        }
        id saved = [matched coreWiFiNetworkProfile];
        if (saved == nil ||
            !ob_responds(saved, @selector(isSystemMode)) || ![saved isSystemMode] ||
            !ob_responds(saved, @selector(isPSK)) || ![saved isPSK] ||
            !ob_responds(saved, @selector(SSID)) || [saved SSID] == nil ||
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
    if (!ob_responds(parameters, @selector(setScanResult:)) ||
        !ob_responds(parameters, @selector(setKnownNetworkProfile:)) ||
        !ob_responds(parameters, @selector(setPassword:))) {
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
static int32_t ob_join_fallback(NSString *target, NSData *targetData, CWInterface *iface) {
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

static void ob_join_worker(OBJoinJob *job) {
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
        int32_t result = ob_join_private(target, targetData, iface, &detail);
        // If the private route is unavailable or has no saved PSK profile (for example an
        // open network on an older macOS), still give networksetup a chance. If that also
        // fails, keep the private failure code in `detail` for the log.
        if (result == -10 || result == -11 || result == -13) {
            int32_t private_result = result;
            int32_t fallback = ob_join_fallback(target, targetData, iface);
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

uint64_t ob_join_start(const uint8_t *ssid, uint64_t len) {
    if (ssid == NULL || len == 0 || len >= OB_SSID_CAP) {
        return 0;
    }
    OBJoinJob *job = (OBJoinJob *)calloc(1, sizeof(OBJoinJob));
    if (job == NULL) {
        return 0;
    }
    job->ssid_len = (uint32_t)len;
    memcpy(job->ssid, ssid, (size_t)len);
    __atomic_store_n(&job->state, 0, __ATOMIC_RELAXED);
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        ob_join_worker(job);
    });
    return (uint64_t)(uintptr_t)job;
}

int32_t ob_join_poll(uint64_t handle) {
    OBJoinJob *job = (OBJoinJob *)(uintptr_t)handle;
    if (job == NULL) {
        return -100;
    }
    return __atomic_load_n(&job->state, __ATOMIC_ACQUIRE);
}

int32_t ob_join_detail(uint64_t handle) {
    OBJoinJob *job = (OBJoinJob *)(uintptr_t)handle;
    if (job == NULL) {
        return 0;
    }
    return job->detail;
}

void ob_join_release(uint64_t handle) {
    OBJoinJob *job = (OBJoinJob *)(uintptr_t)handle;
    if (job != NULL) {
        free(job);
    }
}

// MARK: - Saved networks

static NSArray<NSString *> *g_preferred = nil;

// Runs networksetup synchronously and caches the list; returns its count, or negative on failure.
int32_t ob_preferred_refresh(void) {
    @autoreleasepool {
        CWInterface *iface = [ob_main_wifi() interface];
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

int32_t ob_preferred_count(void) {
    return g_preferred != nil ? (int32_t)g_preferred.count : 0;
}

int32_t ob_preferred_at(int32_t idx, uint8_t *out, uint64_t cap, uint64_t *out_len) {
    *out_len = 0;
    if (g_preferred == nil || idx < 0 || (NSUInteger)idx >= g_preferred.count) {
        return -1;
    }
    NSData *data = [g_preferred[(NSUInteger)idx] dataUsingEncoding:NSUTF8StringEncoding];
    return ob_copy_out(data.bytes, data.length, out, cap, out_len);
}

// MARK: - Logs, settings, login item

void ob_log_append(const uint8_t *path, uint64_t path_len, const uint8_t *line, uint64_t line_len) {
    @autoreleasepool {
        NSString *p = ob_nsstring(path, path_len);
        NSString *msg = ob_nsstring(line, line_len);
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

int32_t ob_open_logs(const uint8_t *path, uint64_t len) {
    @autoreleasepool {
        NSString *p = ob_nsstring(path, len);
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

int32_t ob_open_location_settings(void) {
    @autoreleasepool {
        NSURL *url = [NSURL URLWithString:@"x-apple.systempreferences:com.apple.preference.security?Privacy_LocationServices"];
        if (url == nil) {
            return -1;
        }
        return [[NSWorkspace sharedWorkspace] openURL:url] ? 0 : -1;
    }
}

// SMAppService status values: 0 not registered, 1 enabled, 2 requires approval, 3 not found.
int32_t ob_login_item_status(void) {
    if (@available(macOS 13.0, *)) {
        return (int32_t)[[SMAppService mainAppService] status];
    }
    return -1;
}

int32_t ob_login_item_set(int32_t on) {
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

int32_t ob_single_instance(void) {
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

int32_t ob_process_id(void) {
    return (int32_t)getpid();
}
