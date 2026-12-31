/* Small Linux backend probe used by the simulated-radio / D-Bus mock proof.
 * Calls the same wf_* entry points Blood calls; it is not part of the app. */
#define _GNU_SOURCE

#include "../../whyfy.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void sleep_ms(long ms) {
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
    }
}

static int32_t wait_scan(uint64_t handle) {
    for (int i = 0; i < 600; i++) {
        int32_t st = wf_scan_poll(handle);
        if (st != 0) {
            return st;
        }
        sleep_ms(50);
    }
    return WF_SCAN_ERR_SCAN_FAILED;
}

static int32_t wait_join(uint64_t handle) {
    for (int i = 0; i < 800; i++) {
        int32_t st = wf_join_poll(handle);
        if (st != 0) {
            return st;
        }
        sleep_ms(50);
    }
    return WF_JOIN_ERR_NOT_CONNECTED;
}

static void print_scan(void) {
    uint64_t handle = wf_scan_start();
    if (handle == 0) {
        printf("scan.start=0\n");
        return;
    }
    int32_t st = wait_scan(handle);
    printf("scan.result=%d\n", (int)st);
    if (st == WF_SCAN_DONE) {
        int32_t count = wf_scan_count(handle);
        printf("scan.count=%d\n", (int)count);
        for (int32_t i = 0; i < count; i++) {
            uint8_t ssid[WF_SSID_CAP];
            uint8_t bssid[WF_BSSID_CAP];
            uint64_t slen = 0;
            uint64_t blen = 0;
            int32_t rssi = 0;
            int32_t phy = 0;
            int32_t security = 0;
            int32_t rc = wf_scan_at(handle, i, ssid, sizeof(ssid), &slen,
                                    bssid, sizeof(bssid), &blen, &rssi, &phy, &security);
            printf("scan[%d].rc=%d\n", (int)i, (int)rc);
            if (rc == 0) {
                printf("scan[%d].ssid=%.*s\n", (int)i, (int)slen, (char *)ssid);
                printf("scan[%d].bssid=%.*s\n", (int)i, (int)blen, (char *)bssid);
                printf("scan[%d].rssi=%d\n", (int)i, (int)rssi);
                printf("scan[%d].phy=%d\n", (int)i, (int)phy);
                printf("scan[%d].security=%d\n", (int)i, (int)security);
            }
        }
    }
    wf_scan_release(handle);
}

static void print_current(void) {
    uint8_t ssid[WF_SSID_CAP];
    uint8_t bssid[WF_BSSID_CAP];
    uint64_t slen = 0;
    uint64_t blen = 0;
    int32_t rssi = 0;
    int32_t phy = 0;
    int32_t security = 0;
    int32_t rc = wf_wifi_current(ssid, sizeof(ssid), &slen,
                                 bssid, sizeof(bssid), &blen,
                                 &rssi, &phy, &security, 1);
    printf("current.result=%d\n", (int)rc);
    if (rc == 1) {
        printf("current.ssid=%.*s\n", (int)slen, (char *)ssid);
        printf("current.bssid=%.*s\n", (int)blen, (char *)bssid);
        printf("current.rssi=%d\n", (int)rssi);
        printf("current.phy=%d\n", (int)phy);
        printf("current.security=%d\n", (int)security);
    }
}

static void print_snapshot(void) {
    printf("process_id=%d\n", (int)wf_process_id());
    wf_location_init();
    wf_location_request();
    printf("location=%d\n", (int)wf_location_status());
    printf("power=%d\n", (int)wf_wifi_power());
    uint8_t iface[WF_IFACE_CAP];
    int32_t n = wf_wifi_iface(iface, sizeof(iface));
    printf("iface.result=%d\n", (int)n);
    if (n > 0) {
        printf("iface=%.*s\n", (int)n, (char *)iface);
    }
    int32_t count = wf_preferred_refresh();
    printf("preferred.result=%d\n", (int)count);
    if (count >= 0) {
        int32_t pc = wf_preferred_count();
        for (int32_t i = 0; i < pc; i++) {
            uint8_t name[WF_NAME_CAP];
            uint64_t len = 0;
            int32_t rc = wf_preferred_at(i, name, sizeof(name), &len);
            if (rc == 0) {
                printf("preferred[%d]=%.*s\n", (int)i, (int)len, (char *)name);
            }
        }
    }
    print_current();
    print_scan();
}

static int do_join(const uint8_t *ssid, uint64_t len, const char *tag) {
    uint64_t handle = wf_join_start(ssid, len);
    if (handle == 0) {
        printf("join.%s.start=0\n", tag);
        return 0;
    }
    int32_t st = wait_join(handle);
    int32_t detail = wf_join_detail(handle);
    wf_join_release(handle);
    printf("join.%s.result=%d\n", tag, (int)st);
    printf("join.%s.detail=%d\n", tag, (int)detail);
    return 0;
}

static void scan_watch(void) {
    uint64_t handle = wf_scan_start();
    printf("watch.scan_start=%d\n", handle != 0 ? 1 : 0);
    int32_t last_rc = -999;
    char last_ssid[WF_SSID_CAP + 1];
    last_ssid[0] = '\0';
    for (int i = 0; i < 120; i++) {
        uint8_t ssid[WF_SSID_CAP];
        uint8_t bssid[WF_BSSID_CAP];
        uint64_t slen = 0;
        uint64_t blen = 0;
        int32_t rssi = 0;
        int32_t phy = 0;
        int32_t security = 0;
        int32_t rc = wf_wifi_current(ssid, sizeof(ssid), &slen,
                                     bssid, sizeof(bssid), &blen,
                                     &rssi, &phy, &security, 1);
        char cur[WF_SSID_CAP + 1];
        size_t copy = (rc == 1 && slen <= sizeof(cur) - 1u) ? (size_t)slen : 0u;
        if (copy > 0) {
            memcpy(cur, ssid, copy);
        }
        cur[copy] = '\0';
        if (rc != last_rc || strcmp(cur, last_ssid) != 0 || i % 5 == 0) {
            printf("watch.t=%d current.rc=%d current.ssid=%s current.rssi=%d iface_rc=%d\n",
                   i, (int)rc, cur, (int)rssi, (int)wf_wifi_iface(bssid, sizeof(bssid)));
            last_rc = rc;
            snprintf(last_ssid, sizeof(last_ssid), "%s", cur);
        }
        int32_t st = handle != 0 ? wf_scan_poll(handle) : WF_SCAN_ERR_INVALID_HANDLE;
        if (handle != 0 && st != WF_SCAN_PENDING) {
            printf("watch.scan_result=%d\n", (int)st);
            break;
        }
        sleep_ms(100);
    }
    if (handle != 0) {
        wf_scan_release(handle);
    }
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: wf_probe snapshot|scan|current|preferred|power|join <ssid>|join-invalid\n");
        return 2;
    }
    if (strcmp(argv[1], "snapshot") == 0) {
        print_snapshot();
    } else if (strcmp(argv[1], "scan") == 0) {
        print_scan();
    } else if (strcmp(argv[1], "current") == 0) {
        print_current();
    } else if (strcmp(argv[1], "preferred") == 0) {
        int32_t count = wf_preferred_refresh();
        printf("preferred.result=%d\n", (int)count);
        if (count >= 0) {
            int32_t pc = wf_preferred_count();
            for (int32_t i = 0; i < pc; i++) {
                uint8_t name[WF_NAME_CAP];
                uint64_t len = 0;
                int32_t rc = wf_preferred_at(i, name, sizeof(name), &len);
                if (rc == 0) {
                    printf("preferred[%d]=%.*s\n", (int)i, (int)len, (char *)name);
                }
            }
        }
    } else if (strcmp(argv[1], "power") == 0) {
        printf("power=%d\n", (int)wf_wifi_power());
    } else if (strcmp(argv[1], "join") == 0) {
        if (argc < 3) {
            return 2;
        }
        return do_join((const uint8_t *)argv[2], strlen(argv[2]), "ssid");
    } else if (strcmp(argv[1], "join-invalid") == 0) {
        static const uint8_t bad[] = {0xffu, 0xfeu};
        return do_join(bad, sizeof(bad), "invalid");
    } else if (strcmp(argv[1], "scan-watch") == 0) {
        scan_watch();
    } else {
        fprintf(stderr, "unknown command\n");
        return 2;
    }
    return 0;
}
