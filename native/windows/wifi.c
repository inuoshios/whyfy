/* Windows Wi-Fi backend placeholder for the wf_* contract in native/whyfy.h.
 * Every query reports "not available" until a real backend replaces it. */
#include "../whyfy.h"

#include <stddef.h>

void wf_location_init(void) {}

void wf_location_request(void) {}

int32_t wf_location_status(void) {
    return WF_LOCATION_UNKNOWN;
}

int32_t wf_wifi_power(void) {
    return -1;
}

int32_t wf_wifi_iface(uint8_t *out, uint64_t cap) {
    (void)out;
    (void)cap;
    return -1;
}

int32_t wf_wifi_current(uint8_t *ssid, uint64_t ssid_cap, uint64_t *ssid_len,
                        uint8_t *bssid, uint64_t bssid_cap, uint64_t *bssid_len,
                        int32_t *rssi, int32_t *phy, int32_t *security,
                        int32_t with_details) {
    (void)ssid;
    (void)ssid_cap;
    (void)bssid;
    (void)bssid_cap;
    (void)with_details;
    if (ssid_len != NULL) {
        *ssid_len = 0;
    }
    if (bssid_len != NULL) {
        *bssid_len = 0;
    }
    if (rssi != NULL) {
        *rssi = 0;
    }
    if (phy != NULL) {
        *phy = 0;
    }
    if (security != NULL) {
        *security = 0;
    }
    return -1;
}

uint64_t wf_scan_start(void) {
    return 0;
}

int32_t wf_scan_poll(uint64_t handle) {
    (void)handle;
    return WF_SCAN_ERR_INVALID_HANDLE;
}

int32_t wf_scan_count(uint64_t handle) {
    (void)handle;
    return 0;
}

int32_t wf_scan_at(uint64_t handle, int32_t idx,
                   uint8_t *ssid, uint64_t ssid_cap, uint64_t *ssid_len,
                   uint8_t *bssid, uint64_t bssid_cap, uint64_t *bssid_len,
                   int32_t *rssi, int32_t *phy, int32_t *security) {
    (void)handle;
    (void)idx;
    (void)ssid;
    (void)ssid_cap;
    (void)bssid;
    (void)bssid_cap;
    if (ssid_len != NULL) {
        *ssid_len = 0;
    }
    if (bssid_len != NULL) {
        *bssid_len = 0;
    }
    if (rssi != NULL) {
        *rssi = 0;
    }
    if (phy != NULL) {
        *phy = 0;
    }
    if (security != NULL) {
        *security = 0;
    }
    return -1;
}

void wf_scan_release(uint64_t handle) {
    (void)handle;
}

uint64_t wf_join_start(const uint8_t *ssid, uint64_t len) {
    (void)ssid;
    (void)len;
    return 0;
}

int32_t wf_join_poll(uint64_t handle) {
    (void)handle;
    return WF_JOIN_ERR_INVALID_HANDLE;
}

int32_t wf_join_detail(uint64_t handle) {
    (void)handle;
    return 0;
}

void wf_join_release(uint64_t handle) {
    (void)handle;
}

int32_t wf_preferred_refresh(void) {
    return -1;
}

int32_t wf_preferred_count(void) {
    return 0;
}

int32_t wf_preferred_at(int32_t idx, uint8_t *out, uint64_t cap, uint64_t *out_len) {
    (void)idx;
    (void)out;
    (void)cap;
    if (out_len != NULL) {
        *out_len = 0;
    }
    return -1;
}
