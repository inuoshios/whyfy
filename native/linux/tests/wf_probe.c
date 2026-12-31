/* Small Linux backend probe used by the simulated-radio / D-Bus mock proof.
 * Calls the same wf_* entry points Blood calls; it is not part of the app. */
#define _GNU_SOURCE

#include "../../whyfy.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>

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

static uint64_t mono_us(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) {
        return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
    }
    return 0;
}

static uint64_t realtime_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_REALTIME, &ts) == 0) {
        return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
    }
    return 0;
}

static int write_text_file(const char *path, const char *text) {
    FILE *f = fopen(path, "w");
    if (f == NULL) {
        return -1;
    }
    fputs(text, f);
    fclose(f);
    return 0;
}

static void latency_check(const char *delay_path) {
    wf_location_init();
    uint8_t warm_ssid[WF_SSID_CAP];
    uint8_t bssid[WF_BSSID_CAP];
    uint64_t warm_len = 0, blen = 0;
    int32_t rssi = 0, phy = 0, security = 0;
    int32_t warm_rc = -1;
    for (int i = 0; i < 300; i++) {
        warm_rc = wf_wifi_current(warm_ssid, sizeof(warm_ssid), &warm_len,
                                  bssid, sizeof(bssid), &blen,
                                  &rssi, &phy, &security, 1);
        if (warm_rc == 1) {
            break;
        }
        sleep_ms(10);
    }
    if (warm_rc != 1 || warm_len == 0 || warm_len > sizeof(warm_ssid)) {
        printf("latency.ok=0\nlatency.warm_rc=%d\n", (int)warm_rc);
        return;
    }
    int32_t pref = wf_preferred_refresh();

    /* Baseline normal latency. */
    uint64_t t0 = mono_us();
    int32_t normal_rc = wf_wifi_current(warm_ssid, sizeof(warm_ssid), &warm_len,
                                        bssid, sizeof(bssid), &blen,
                                        &rssi, &phy, &security, 1);
    uint64_t normal_cur_us = mono_us() - t0;

    if (write_text_file(delay_path, "800\n") != 0) {
        printf("latency.ok=0\n");
        return;
    }
    sleep_ms(900);

    uint8_t now_ssid[WF_SSID_CAP];
    uint64_t now_len = 0;
    int32_t now_rc = 0, now_rssi = 0;
    t0 = mono_us();
    now_rc = wf_wifi_current(now_ssid, sizeof(now_ssid), &now_len,
                             bssid, sizeof(bssid), &blen,
                             &now_rssi, &phy, &security, 1);
    uint64_t cur_us = mono_us() - t0;
    t0 = mono_us();
    int32_t pw = wf_wifi_power();
    uint64_t power_us = mono_us() - t0;
    uint8_t iface[WF_IFACE_CAP];
    t0 = mono_us();
    int32_t iface_rc = wf_wifi_iface(iface, sizeof(iface));
    uint64_t iface_us = mono_us() - t0;
    t0 = mono_us();
    int32_t pref_slow = wf_preferred_refresh();
    uint64_t pref_us = mono_us() - t0;
    int32_t after_count = wf_preferred_count();

    int same_ssid = (now_rc == 1 && now_len == warm_len &&
                     memcmp(now_ssid, warm_ssid, (size_t)warm_len) == 0);
    (void)write_text_file(delay_path, "0\n");
    printf("latency.normal_current_us=%llu\n", (unsigned long long)normal_cur_us);
    printf("latency.current_us=%llu\n", (unsigned long long)cur_us);
    printf("latency.power_us=%llu\n", (unsigned long long)power_us);
    printf("latency.iface_us=%llu\n", (unsigned long long)iface_us);
    printf("latency.preferred_us=%llu\n", (unsigned long long)pref_us);
    printf("latency.current_rc=%d\n", (int)now_rc);
    printf("latency.current_same_ssid=%d\n", same_ssid);
    printf("latency.power=%d\n", (int)pw);
    printf("latency.iface_rc=%d\n", (int)iface_rc);
    printf("latency.preferred_before=%d\n", (int)pref);
    printf("latency.preferred_after=%d\n", (int)pref_slow);
    printf("latency.preferred_count=%d\n", (int)after_count);
    int ok = normal_rc == 1 && cur_us <= 50000u && power_us <= 50000u &&
             iface_us <= 50000u && pref_us <= 250000u && same_ssid &&
             pw >= 0 && iface_rc > 0;
    printf("latency.ok=%d\n", ok);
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

static void idle_check(int seconds, const char *ready_path) {
    if (seconds <= 0) {
        seconds = 10;
    }
    wf_location_init();
    wf_location_request();
    uint8_t ssid[WF_SSID_CAP];
    uint8_t bssid[WF_BSSID_CAP];
    uint64_t slen = 0, blen = 0;
    int32_t rssi = 0, phy = 0, security = 0;
    int32_t rc = -1;
    for (int i = 0; i < 100; i++) {
        rc = wf_wifi_current(ssid, sizeof(ssid), &slen,
                             bssid, sizeof(bssid), &blen,
                             &rssi, &phy, &security, 0);
        if (rc == 1 || rc == 0) {
            break;
        }
        sleep_ms(10);
    }
    char start_ssid[WF_SSID_CAP + 1];
    size_t copy = (rc == 1 && slen <= sizeof(start_ssid) - 1u) ? (size_t)slen : 0u;
    if (copy > 0) {
        memcpy(start_ssid, ssid, copy);
    }
    start_ssid[copy] = '\0';

    struct rusage r0;
    struct rusage r1;
    (void)getrusage(RUSAGE_SELF, &r0);
    uint64_t t0 = mono_us();
    if (ready_path != NULL && ready_path[0] != '\0') {
        if (write_text_file(ready_path, "ready\n") != 0) {
            printf("idle.ready_write_failed=1\n");
        }
    }
    uint64_t target = (uint64_t)seconds * 1000000u;
    uint64_t elapsed = 0;
    int ticks = 0;
    int32_t last_rc = rc;
    int32_t last_power = 0;
    for (;;) {
        sleep_ms(100);
        elapsed = mono_us() - t0;
        ticks++;
        if (ticks % 10 == 0) {
            /* Mimic the app's once-a-second cached reads from the main loop. */
            last_power = wf_wifi_power();
            last_rc = wf_wifi_current(ssid, sizeof(ssid), &slen,
                                      bssid, sizeof(bssid), &blen,
                                      &rssi, &phy, &security, 0);
        }
        if (elapsed >= target) {
            break;
        }
    }
    (void)getrusage(RUSAGE_SELF, &r1);
    unsigned long long cpu_ms =
        (unsigned long long)((r1.ru_utime.tv_sec - r0.ru_utime.tv_sec) * 1000 +
                             (r1.ru_utime.tv_usec - r0.ru_utime.tv_usec) / 1000 +
                             (r1.ru_stime.tv_sec - r0.ru_stime.tv_sec) * 1000 +
                             (r1.ru_stime.tv_usec - r0.ru_stime.tv_usec) / 1000);
    printf("idle.seconds=%d\n", seconds);
    printf("idle.elapsed_ms=%llu\n", (unsigned long long)(elapsed / 1000u));
    printf("idle.cpu_ms=%llu\n", cpu_ms);
    printf("idle.start_rc=%d\n", (int)rc);
    printf("idle.start_ssid=%s\n", start_ssid);
    printf("idle.last_rc=%d\n", (int)last_rc);
    printf("idle.last_power=%d\n", (int)last_power);
}

static int file_exists(const char *path) {
    return path != NULL && path[0] != '\0' && access(path, F_OK) == 0;
}

static int preferred_contains(const char *expected) {
    int32_t count = wf_preferred_count();
    for (int32_t i = 0; i < count; i++) {
        uint8_t name[WF_NAME_CAP];
        uint64_t len = 0;
        if (wf_preferred_at(i, name, sizeof(name), &len) != 0) {
            continue;
        }
        if (len == strlen(expected) && memcmp(name, expected, (size_t)len) == 0) {
            return 1;
        }
    }
    return 0;
}

static void wait_current_cmd(uint64_t timeout_ms) {
    wf_location_init();
    wf_location_request();
    uint64_t t0 = mono_us();
    uint8_t ssid[WF_SSID_CAP];
    uint8_t bssid[WF_BSSID_CAP];
    uint64_t slen = 0, blen = 0;
    int32_t rssi = 0, phy = 0, security = 0;
    int32_t rc = -1;
    for (;;) {
        rc = wf_wifi_current(ssid, sizeof(ssid), &slen,
                             bssid, sizeof(bssid), &blen,
                             &rssi, &phy, &security, 1);
        uint64_t elapsed = (mono_us() - t0) / 1000u;
        if (rc == 1 || rc == 0 || elapsed >= timeout_ms) {
            break;
        }
        sleep_ms(50);
    }
    char text[WF_SSID_CAP + 1];
    size_t copy = (rc == 1 && slen <= sizeof(text) - 1u) ? (size_t)slen : 0u;
    if (copy > 0) {
        memcpy(text, ssid, copy);
    }
    text[copy] = '\0';
    printf("wait.current_ms=%llu\n", (unsigned long long)((mono_us() - t0) / 1000u));
    printf("wait.current_rc=%d\n", (int)rc);
    printf("wait.current_ssid=%s\n", text);
    printf("wait.power=%d\n", (int)wf_wifi_power());
}

static void wait_preferred_cmd(uint64_t timeout_ms, int32_t min_count) {
    wf_location_init();
    wf_location_request();
    uint64_t t0 = mono_us();
    int32_t first = wf_preferred_refresh();
    int32_t count = wf_preferred_count();
    for (;;) {
        count = wf_preferred_count();
        if (count >= min_count) {
            break;
        }
        if ((mono_us() - t0) / 1000u >= timeout_ms) {
            break;
        }
        sleep_ms(50);
    }
    uint8_t ssid[WF_SSID_CAP];
    uint8_t bssid[WF_BSSID_CAP];
    uint64_t slen = 0, blen = 0;
    int32_t rssi = 0, phy = 0, security = 0;
    int32_t rc = wf_wifi_current(ssid, sizeof(ssid), &slen,
                                 bssid, sizeof(bssid), &blen,
                                 &rssi, &phy, &security, 0);
    char text[WF_SSID_CAP + 1];
    size_t copy = (rc == 1 && slen <= sizeof(text) - 1u) ? (size_t)slen : 0u;
    if (copy > 0) {
        memcpy(text, ssid, copy);
    }
    text[copy] = '\0';
    printf("wait.preferred_first=%d\n", (int)first);
    printf("wait.preferred_ms=%llu\n", (unsigned long long)((mono_us() - t0) / 1000u));
    printf("wait.preferred_count=%d\n", (int)count);
    printf("wait.preferred_current_rc=%d\n", (int)rc);
    printf("wait.preferred_current_ssid=%s\n", text);
    printf("wait.preferred_power=%d\n", (int)wf_wifi_power());
}

static void detect_current_cmd(const char *trigger, const char *expected,
                               uint64_t timeout_ms) {
    wf_location_init();
    wf_location_request();
    uint8_t ssid[WF_SSID_CAP];
    uint8_t bssid[WF_BSSID_CAP];
    uint64_t slen = 0, blen = 0;
    int32_t rssi = 0, phy = 0, security = 0;
    int32_t rc = -1;
    for (int i = 0; i < 100; i++) {
        rc = wf_wifi_current(ssid, sizeof(ssid), &slen,
                             bssid, sizeof(bssid), &blen,
                             &rssi, &phy, &security, 0);
        if (rc == 1 || rc == 0) {
            break;
        }
        sleep_ms(50);
    }
    char text[WF_SSID_CAP + 1];
    size_t copy = (rc == 1 && slen <= sizeof(text) - 1u) ? (size_t)slen : 0u;
    if (copy > 0) {
        memcpy(text, ssid, copy);
    }
    text[copy] = '\0';
    printf("detect.ready=1\ndetect.initial_rc=%d\ndetect.initial_ssid=%s\n",
           (int)rc, text);
    fflush(stdout);
    for (int i = 0; i < 3000 && !file_exists(trigger); i++) {
        sleep_ms(10);
    }
    int want_disconnected = strcmp(expected, "-") == 0;
    uint64_t t0 = mono_us();
    uint64_t match_ms = 0;
    int matched = 0;
    for (;;) {
        rc = wf_wifi_current(ssid, sizeof(ssid), &slen,
                             bssid, sizeof(bssid), &blen,
                             &rssi, &phy, &security, 0);
        copy = (rc == 1 && slen <= sizeof(text) - 1u) ? (size_t)slen : 0u;
        if (copy > 0) {
            memcpy(text, ssid, copy);
        }
        text[copy] = '\0';
        if (want_disconnected) {
            matched = rc != 1;
        } else {
            matched = rc == 1 && strcmp(text, expected) == 0;
        }
        if (matched) {
            match_ms = realtime_ms();
            break;
        }
        if ((mono_us() - t0) / 1000u >= timeout_ms) {
            break;
        }
        sleep_ms(50);
    }
    printf("detect.current_ms=%llu\ndetect.match_ms=%llu\n"
           "detect.current_rc=%d\ndetect.current_ssid=%s\n"
           "detect.current_ok=%d\n",
           (unsigned long long)((mono_us() - t0) / 1000u),
           (unsigned long long)match_ms, (int)rc, text, matched);
}

static void detect_saved_cmd(const char *trigger, const char *expected,
                             int want_present, uint64_t timeout_ms) {
    wf_location_init();
    wf_location_request();
    uint64_t ready0 = mono_us();
    (void)wf_preferred_refresh();
    while (wf_preferred_count() <= 0 && (mono_us() - ready0) / 1000u < 3000u) {
        sleep_ms(50);
    }
    printf("detect.saved_ready=1\ndetect.saved_initial_count=%d\n",
           (int)wf_preferred_count());
    fflush(stdout);
    for (int i = 0; i < 3000 && !file_exists(trigger); i++) {
        sleep_ms(10);
    }
    uint64_t t0 = mono_us();
    int found = preferred_contains(expected);
    int matched = 0;
    for (;;) {
        found = preferred_contains(expected);
        matched = want_present ? found : !found;
        if (matched || (mono_us() - t0) / 1000u >= timeout_ms) {
            break;
        }
        sleep_ms(50);
    }
    printf("detect.saved_ms=%llu\ndetect.saved_present=%d\ndetect.saved_ok=%d\n"
           "detect.saved_count=%d\n",
           (unsigned long long)((mono_us() - t0) / 1000u), found, matched,
           (int)wf_preferred_count());
}

static void stale_cmd(const char *trigger, uint64_t timeout_ms) {
    wf_location_init();
    wf_location_request();
    uint8_t ssid[WF_SSID_CAP];
    uint8_t bssid[WF_BSSID_CAP];
    uint64_t slen = 0, blen = 0;
    int32_t rssi = 0, phy = 0, security = 0;
    int32_t rc = -1;
    for (int i = 0; i < 200; i++) {
        rc = wf_wifi_current(ssid, sizeof(ssid), &slen,
                             bssid, sizeof(bssid), &blen,
                             &rssi, &phy, &security, 0);
        if (rc == 1 && wf_wifi_power() == 1) {
            break;
        }
        sleep_ms(50);
    }
    char text[WF_SSID_CAP + 1];
    size_t copy = (rc == 1 && slen <= sizeof(text) - 1u) ? (size_t)slen : 0u;
    if (copy > 0) {
        memcpy(text, ssid, copy);
    }
    text[copy] = '\0';
    printf("stale.ready=1\nstale.ssid=%s\n", text);
    fflush(stdout);
    for (int i = 0; i < 1000 && !file_exists(trigger); i++) {
        sleep_ms(10);
    }
    uint64_t t0 = mono_us();
    for (;;) {
        rc = wf_wifi_current(ssid, sizeof(ssid), &slen,
                             bssid, sizeof(bssid), &blen,
                             &rssi, &phy, &security, 0);
        int32_t pw = wf_wifi_power();
        if (rc != 1 || pw != 1) {
            break;
        }
        if ((mono_us() - t0) / 1000u >= timeout_ms) {
            break;
        }
        sleep_ms(250);
    }
    uint8_t iface[WF_IFACE_CAP];
    int32_t iface_rc = wf_wifi_iface(iface, sizeof(iface));
    printf("stale.ms=%llu\n", (unsigned long long)((mono_us() - t0) / 1000u));
    printf("stale.current_rc=%d\n", (int)rc);
    printf("stale.power=%d\n", (int)wf_wifi_power());
    printf("stale.iface_rc=%d\n", (int)iface_rc);
    printf("stale.preferred_count=%d\n", (int)wf_preferred_count());
    printf("stale.preferred_refresh=%d\n", (int)wf_preferred_refresh());
}

static void detect_power_cmd(const char *trigger, int32_t expected,
                             uint64_t timeout_ms) {
    wf_location_init();
    wf_location_request();
    int32_t pw = wf_wifi_power();
    printf("detect.power_ready=1\ndetect.power_start=%d\n", (int)pw);
    fflush(stdout);
    for (int i = 0; i < 3000 && !file_exists(trigger); i++) {
        sleep_ms(10);
    }
    uint64_t t0 = mono_us();
    int matched = 0;
    for (;;) {
        pw = wf_wifi_power();
        matched = pw == expected;
        if (matched || (mono_us() - t0) / 1000u >= timeout_ms) {
            break;
        }
        sleep_ms(50);
    }
    printf("detect.power_ms=%llu\ndetect.power=%d\ndetect.power_ok=%d\n",
           (unsigned long long)((mono_us() - t0) / 1000u), (int)pw, matched);
}

static void detect_bssid_cmd(const char *trigger, const char *expected,
                             uint64_t timeout_ms) {
    wf_location_init();
    wf_location_request();
    uint8_t ssid[WF_SSID_CAP];
    uint8_t bssid[WF_BSSID_CAP];
    uint64_t slen = 0, blen = 0;
    int32_t rssi = 0, phy = 0, security = 0;
    int32_t rc = -1;
    for (int i = 0; i < 100; i++) {
        rc = wf_wifi_current(ssid, sizeof(ssid), &slen,
                             bssid, sizeof(bssid), &blen,
                             &rssi, &phy, &security, 1);
        if (rc == 1) {
            break;
        }
        sleep_ms(50);
    }
    char text[WF_BSSID_CAP + 1];
    size_t copy = (blen <= sizeof(text) - 1u) ? (size_t)blen : 0u;
    if (copy > 0) {
        memcpy(text, bssid, copy);
    }
    text[copy] = '\0';
    printf("detect.bssid_ready=1\ndetect.bssid_start_rc=%d\ndetect.bssid_start=%s\n",
           (int)rc, text);
    fflush(stdout);
    for (int i = 0; i < 3000 && !file_exists(trigger); i++) {
        sleep_ms(10);
    }
    uint64_t t0 = mono_us();
    int matched = 0;
    for (;;) {
        rc = wf_wifi_current(ssid, sizeof(ssid), &slen,
                             bssid, sizeof(bssid), &blen,
                             &rssi, &phy, &security, 1);
        copy = (blen <= sizeof(text) - 1u) ? (size_t)blen : 0u;
        if (copy > 0) {
            memcpy(text, bssid, copy);
        }
        text[copy] = '\0';
        matched = rc == 1 && strcmp(text, expected) == 0;
        if (matched || (mono_us() - t0) / 1000u >= timeout_ms) {
            break;
        }
        sleep_ms(50);
    }
    printf("detect.bssid_ms=%llu\ndetect.bssid=%s\ndetect.bssid_ok=%d\n",
           (unsigned long long)((mono_us() - t0) / 1000u), text, matched);
}

static void stress_cmd(int seconds) {
    if (seconds <= 0) {
        seconds = 60;
    }
    wf_location_init();
    wf_location_request();
    static const char *targets[] = {
        "whyfy-test-a", "whyfy-test-b", "whyfy-test-fail", "whyfy-test-denied"
    };
    uint64_t end = mono_us() + (uint64_t)seconds * 1000000u;
    uint64_t scan_handle = 0;
    uint64_t join_handle = 0;
    uint64_t next_pref = 0;
    int target_index = 0;
    unsigned scans = 0;
    unsigned joins = 0;
    uint8_t ssid[WF_SSID_CAP];
    uint8_t bssid[WF_BSSID_CAP];
    uint8_t iface[WF_IFACE_CAP];
    while (mono_us() < end) {
        if (scan_handle == 0) {
            scan_handle = wf_scan_start();
        }
        if (join_handle == 0) {
            const char *target = targets[target_index % 4];
            target_index++;
            join_handle = wf_join_start((const uint8_t *)target, strlen(target));
        }
        if (scan_handle != 0) {
            int32_t st = wf_scan_poll(scan_handle);
            if (st != 0) {
                if (st == WF_SCAN_DONE) {
                    int32_t count = wf_scan_count(scan_handle);
                    for (int32_t i = 0; i < count && i < 4; i++) {
                        uint64_t slen = 0, blen = 0;
                        int32_t rssi = 0, phy = 0, sec = 0;
                        (void)wf_scan_at(scan_handle, i, ssid, sizeof(ssid), &slen,
                                         bssid, sizeof(bssid), &blen, &rssi, &phy,
                                         &sec);
                    }
                }
                wf_scan_release(scan_handle);
                scan_handle = 0;
                scans++;
            }
        }
        if (join_handle != 0) {
            int32_t st = wf_join_poll(join_handle);
            if (st != 0) {
                (void)wf_join_detail(join_handle);
                wf_join_release(join_handle);
                join_handle = 0;
                joins++;
            }
        }
        (void)wf_wifi_power();
        (void)wf_wifi_iface(iface, sizeof(iface));
        uint64_t slen = 0, blen = 0;
        int32_t rssi = 0, phy = 0, sec = 0;
        (void)wf_wifi_current(ssid, sizeof(ssid), &slen, bssid, sizeof(bssid),
                              &blen, &rssi, &phy, &sec, (target_index & 1) != 0);
        if (mono_us() >= next_pref) {
            next_pref = mono_us() + 500000u;
            (void)wf_preferred_refresh();
            int32_t count = wf_preferred_count();
            for (int32_t i = 0; i < count && i < 8; i++) {
                uint8_t name[WF_NAME_CAP];
                uint64_t len = 0;
                (void)wf_preferred_at(i, name, sizeof(name), &len);
            }
        }
        sleep_ms(20);
    }
    while (scan_handle != 0 || join_handle != 0) {
        if (scan_handle != 0) {
            int32_t st = wf_scan_poll(scan_handle);
            if (st != 0) {
                if (st == WF_SCAN_DONE) {
                    int32_t count = wf_scan_count(scan_handle);
                    for (int32_t i = 0; i < count && i < 4; i++) {
                        uint64_t slen = 0, blen = 0;
                        int32_t rssi = 0, phy = 0, sec = 0;
                        (void)wf_scan_at(scan_handle, i, ssid, sizeof(ssid), &slen,
                                         bssid, sizeof(bssid), &blen, &rssi, &phy,
                                         &sec);
                    }
                }
                wf_scan_release(scan_handle);
                scan_handle = 0;
                scans++;
            }
        }
        if (join_handle != 0) {
            int32_t st = wf_join_poll(join_handle);
            if (st != 0) {
                (void)wf_join_detail(join_handle);
                wf_join_release(join_handle);
                join_handle = 0;
                joins++;
            }
        }
        sleep_ms(20);
    }
    printf("stress.seconds=%d\nstress.scans=%u\nstress.joins=%u\nstress.done=1\n",
           seconds, scans, joins);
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
    } else if (strcmp(argv[1], "latency") == 0) {
        if (argc < 3) {
            return 2;
        }
        latency_check(argv[2]);
    } else if (strcmp(argv[1], "idle") == 0) {
        int seconds = argc >= 3 ? atoi(argv[2]) : 10;
        const char *ready = argc >= 4 ? argv[3] : NULL;
        idle_check(seconds, ready);
    } else if (strcmp(argv[1], "wait-current") == 0) {
        uint64_t timeout_ms = argc >= 3 ? (uint64_t)strtoull(argv[2], NULL, 10) : 3000u;
        wait_current_cmd(timeout_ms);
    } else if (strcmp(argv[1], "wait-preferred") == 0) {
        uint64_t timeout_ms = argc >= 4 ? (uint64_t)strtoull(argv[2], NULL, 10) : 5000u;
        int32_t min_count = argc >= 4 ? atoi(argv[3]) : 1;
        wait_preferred_cmd(timeout_ms, min_count);
    } else if (strcmp(argv[1], "detect-current") == 0) {
        if (argc < 5) {
            return 2;
        }
        detect_current_cmd(argv[2], argv[3], (uint64_t)strtoull(argv[4], NULL, 10));
    } else if (strcmp(argv[1], "detect-saved") == 0) {
        if (argc < 6) {
            return 2;
        }
        detect_saved_cmd(argv[2], argv[3], atoi(argv[4]),
                         (uint64_t)strtoull(argv[5], NULL, 10));
    } else if (strcmp(argv[1], "stale") == 0) {
        if (argc < 4) {
            return 2;
        }
        stale_cmd(argv[2], (uint64_t)strtoull(argv[3], NULL, 10));
    } else if (strcmp(argv[1], "detect-power") == 0) {
        if (argc < 5) {
            return 2;
        }
        detect_power_cmd(argv[2], atoi(argv[3]),
                         (uint64_t)strtoull(argv[4], NULL, 10));
    } else if (strcmp(argv[1], "detect-bssid") == 0) {
        if (argc < 5) {
            return 2;
        }
        detect_bssid_cmd(argv[2], argv[3],
                         (uint64_t)strtoull(argv[4], NULL, 10));
    } else if (strcmp(argv[1], "stress") == 0) {
        int seconds = argc >= 3 ? atoi(argv[2]) : 60;
        stress_cmd(seconds);
    } else {
        fprintf(stderr, "unknown command\n");
        return 2;
    }
    return 0;
}
