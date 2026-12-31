/* Pure helpers shared by the Linux NetworkManager backend and its C tests.
 *
 * Signal conversion
 * -----------------
 * NetworkManager's D-Bus AccessPoint.Strength is a 0..100 quality value, not
 * dBm. NetworkManager derives it from a link-quality scale that saturates for
 * strong signals (around -40 dBm). Whyfy's switching rules need negative dBm
 * values and the contract forbids mixing scales inside one scan, so every
 * Strength value (scan records and the connected network's live reading) is
 * converted with the same documented linear mapping:
 *
 *     strength 0   -> -100 dBm
 *     strength 50  ->  -70 dBm
 *     strength 100 ->  -40 dBm
 *
 * In formula form: dBm = -100 + round(strength * 3 / 5). The result is always
 * in [-100, -40], so it is never the contract's "unknown" value 0.
 *
 * NetworkManager's quality scale stops at 100, i.e. -40 dBm here: any signal
 * at or above roughly -40 dBm is reported as Strength 100. Two very strong
 * networks therefore look identical to the switching policy and no switch
 * happens between them, even if one is physically stronger.
 */
#ifndef WHYFY_LINUX_WIFI_LOGIC_H
#define WHYFY_LINUX_WIFI_LOGIC_H

#include "../whyfy.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* NetworkManager AP Flags / WpaFlags / RsnFlags bits (nm-dbus-interface.h).
 * Kept here so parsing and mapping can be unit-tested without NetworkManager
 * headers or D-Bus. */
#define WF_NM_AP_FLAG_PRIVACY 0x00000001u
#define WF_NM_AP_FLAG_WPS 0x00000002u
#define WF_NM_AP_FLAG_WPS_PBC 0x00000004u
#define WF_NM_AP_FLAG_WPS_PIN 0x00000008u

#define WF_NM_AP_SEC_PAIR_WEP40 0x00000001u
#define WF_NM_AP_SEC_PAIR_WEP104 0x00000002u
#define WF_NM_AP_SEC_PAIR_TKIP 0x00000004u
#define WF_NM_AP_SEC_PAIR_CCMP 0x00000008u
#define WF_NM_AP_SEC_GROUP_WEP40 0x00000010u
#define WF_NM_AP_SEC_GROUP_WEP104 0x00000020u
#define WF_NM_AP_SEC_GROUP_TKIP 0x00000040u
#define WF_NM_AP_SEC_GROUP_CCMP 0x00000080u
#define WF_NM_AP_SEC_KEY_MGMT_PSK 0x00000100u
#define WF_NM_AP_SEC_KEY_MGMT_802_1X 0x00000200u
#define WF_NM_AP_SEC_KEY_MGMT_SAE 0x00000400u
#define WF_NM_AP_SEC_KEY_MGMT_OWE 0x00000800u
#define WF_NM_AP_SEC_KEY_MGMT_OWE_TM 0x00001000u
#define WF_NM_AP_SEC_KEY_MGMT_EAP_SUITE_B_192 0x00002000u

#define WF_NM_AP_SEC_WEP_MASK \
    (WF_NM_AP_SEC_PAIR_WEP40 | WF_NM_AP_SEC_PAIR_WEP104 | WF_NM_AP_SEC_GROUP_WEP40 | \
     WF_NM_AP_SEC_GROUP_WEP104)
#define WF_NM_AP_SEC_CIPHER_MASK \
    (WF_NM_AP_SEC_PAIR_TKIP | WF_NM_AP_SEC_PAIR_CCMP | WF_NM_AP_SEC_GROUP_TKIP | \
     WF_NM_AP_SEC_GROUP_CCMP)
#define WF_NM_AP_SEC_KNOWN_KM \
    (WF_NM_AP_SEC_KEY_MGMT_PSK | WF_NM_AP_SEC_KEY_MGMT_802_1X | WF_NM_AP_SEC_KEY_MGMT_SAE | \
     WF_NM_AP_SEC_KEY_MGMT_OWE | WF_NM_AP_SEC_KEY_MGMT_OWE_TM | \
     WF_NM_AP_SEC_KEY_MGMT_EAP_SUITE_B_192)
#define WF_NM_AP_SEC_ALL_KNOWN \
    (WF_NM_AP_SEC_CIPHER_MASK | WF_NM_AP_SEC_WEP_MASK | WF_NM_AP_SEC_KNOWN_KM)

/* NetworkManager device state and 802.11 mode values used to choose the one
 * managed client-mode Wi-Fi adapter Whyfy reports and operates on. */
#define WF_NM_DEVICE_STATE_UNMANAGED 10
#define WF_NM_DEVICE_STATE_UNAVAILABLE 20
#define WF_NM_DEVICE_STATE_DISCONNECTED 30
#define WF_NM_DEVICE_STATE_PREPARE 40
#define WF_NM_DEVICE_STATE_CONFIG 50
#define WF_NM_DEVICE_STATE_NEED_AUTH 60
#define WF_NM_DEVICE_STATE_IP_CONFIG 70
#define WF_NM_DEVICE_STATE_IP_CHECK 80
#define WF_NM_DEVICE_STATE_SECONDARIES 90
#define WF_NM_DEVICE_STATE_ACTIVATED 100
#define WF_NM_DEVICE_STATE_DEACTIVATING 110
#define WF_NM_DEVICE_STATE_FAILED 120
#define WF_NM_WIFI_MODE_UNKNOWN 0
#define WF_NM_WIFI_MODE_ADHOC 1
#define WF_NM_WIFI_MODE_INFRA 2
#define WF_NM_WIFI_MODE_AP 3
#define WF_NM_WIFI_MODE_MESH 4

typedef struct {
    int32_t mode;    /* WiFi Mode property; 0/-1 when unknown, 2 infrastructure */
    int managed;     /* Device.Managed; 1 when unknown */
    int32_t state;   /* Device.State */
} WFDeviceChoice;

static inline int wf_device_choice_is_client(const WFDeviceChoice *d) {
    if (d == NULL) {
        return 0;
    }
    if (!d->managed) {
        return 0;
    }
    if (d->state == WF_NM_DEVICE_STATE_UNMANAGED) {
        return 0;
    }
    /* Only infrastructure/client mode; unknown (0 or unreadable -1) is allowed
     * for older NetworkManager/drivers, but ad-hoc, AP and mesh are rejected.
     * P2P devices are a separate DeviceType and never reach this list. */
    if (d->mode != WF_NM_WIFI_MODE_UNKNOWN && d->mode != -1 &&
        d->mode != WF_NM_WIFI_MODE_INFRA) {
        return 0;
    }
    return 1;
}

static inline int wf_device_state_is_changing(uint32_t state) {
    return state == WF_NM_DEVICE_STATE_PREPARE ||
           state == WF_NM_DEVICE_STATE_CONFIG ||
           state == WF_NM_DEVICE_STATE_NEED_AUTH ||
           state == WF_NM_DEVICE_STATE_IP_CONFIG ||
           state == WF_NM_DEVICE_STATE_IP_CHECK ||
           state == WF_NM_DEVICE_STATE_SECONDARIES ||
           state == WF_NM_DEVICE_STATE_DEACTIVATING;
}

/* Choose the single managed client-mode Wi-Fi adapter used consistently by
 * iface, power, scan, current and join: the first connected (ACTIVATED) client
 * adapter wins; otherwise the first eligible client adapter in enumeration
 * order. Returns -1 when no managed client-mode Wi-Fi adapter exists. */
static inline int32_t wf_choose_wifi_device(const WFDeviceChoice *devs, size_t count) {
    int32_t first = -1;
    if (devs == NULL) {
        return -1;
    }
    for (size_t i = 0; i < count; i++) {
        if (!wf_device_choice_is_client(&devs[i])) {
            continue;
        }
        if (devs[i].state == WF_NM_DEVICE_STATE_ACTIVATED) {
            return (int32_t)i;
        }
        if (first < 0) {
            first = (int32_t)i;
        }
    }
    return first;
}

static inline int32_t wf_nm_strength_to_dbm(uint8_t strength) {
    uint32_t s = (uint32_t)strength;
    if (s > 100u) {
        s = 100u;
    }
    return -100 + (int32_t)((3u * s + 2u) / 5u);
}

static inline int32_t wf_nm_security(uint32_t flags, uint32_t wpa_flags, uint32_t rsn_flags) {
    if ((rsn_flags & WF_NM_AP_SEC_KEY_MGMT_EAP_SUITE_B_192) != 0u) {
        return WF_SECURITY_WPA3_ENTERPRISE;
    }
    if ((rsn_flags & WF_NM_AP_SEC_KEY_MGMT_SAE) != 0u) {
        return WF_SECURITY_WPA3;
    }
    if ((rsn_flags & (WF_NM_AP_SEC_KEY_MGMT_OWE | WF_NM_AP_SEC_KEY_MGMT_OWE_TM)) != 0u) {
        return WF_SECURITY_OWE;
    }
    if ((rsn_flags & WF_NM_AP_SEC_KEY_MGMT_802_1X) != 0u) {
        return WF_SECURITY_WPA2_ENTERPRISE;
    }
    if ((wpa_flags & WF_NM_AP_SEC_KEY_MGMT_802_1X) != 0u) {
        return WF_SECURITY_WPA_ENTERPRISE;
    }
    if ((rsn_flags & WF_NM_AP_SEC_KEY_MGMT_PSK) != 0u ||
        (rsn_flags & WF_NM_AP_SEC_CIPHER_MASK) != 0u) {
        return WF_SECURITY_WPA2;
    }
    if ((wpa_flags & WF_NM_AP_SEC_KEY_MGMT_PSK) != 0u ||
        (wpa_flags & WF_NM_AP_SEC_CIPHER_MASK) != 0u) {
        return WF_SECURITY_WPA;
    }
    if (((flags & WF_NM_AP_FLAG_PRIVACY) != 0u) ||
        ((wpa_flags & WF_NM_AP_SEC_WEP_MASK) != 0u) ||
        ((rsn_flags & WF_NM_AP_SEC_WEP_MASK) != 0u)) {
        if ((wpa_flags & ~WF_NM_AP_SEC_WEP_MASK) != 0u ||
            (rsn_flags & ~WF_NM_AP_SEC_WEP_MASK) != 0u) {
            return WF_SECURITY_UNKNOWN;
        }
        return WF_SECURITY_WEP;
    }
    if (wpa_flags != 0u || rsn_flags != 0u) {
        return WF_SECURITY_UNKNOWN;
    }
    return WF_SECURITY_OPEN;
}

/* NetworkManager does not expose a PHY mode property on AccessPoint. This maps
 * the reported Frequency and MaxBitrate (kbit/s) to the closest contract PHY
 * with the same heuristic on every record; 0 (unknown) is returned when the
 * band/rate cannot identify one. 6 GHz is 802.11ax only. */
static inline int32_t wf_nm_phy_mode(uint32_t frequency_mhz, uint32_t max_bitrate_kbps) {
    if (frequency_mhz >= 5925u && frequency_mhz <= 7125u) {
        return WF_PHY_11AX;
    }
    if (frequency_mhz >= 2400u && frequency_mhz <= 2500u) {
        if (max_bitrate_kbps == 0u) {
            return WF_PHY_UNKNOWN;
        }
        if (max_bitrate_kbps <= 11000u) {
            return WF_PHY_11B;
        }
        if (max_bitrate_kbps <= 54000u) {
            return WF_PHY_11G;
        }
        return WF_PHY_11N;
    }
    if (frequency_mhz >= 4900u && frequency_mhz <= 5895u) {
        if (max_bitrate_kbps == 0u) {
            return WF_PHY_UNKNOWN;
        }
        if (max_bitrate_kbps <= 54000u) {
            return WF_PHY_11A;
        }
        if (max_bitrate_kbps <= 600000u) {
            return WF_PHY_11N;
        }
        return WF_PHY_11AC;
    }
    return WF_PHY_UNKNOWN;
}

/* Strict UTF-8 validation for untrusted SSID bytes. Embedded NUL is rejected
 * because these names cross C string boundaries (logs, D-Bus text fields,
 * desktop markup). Overlong encodings, surrogates and > U+10FFFF are rejected. */
static inline int wf_utf8_valid(const uint8_t *s, size_t len) {
    size_t i = 0;
    while (i < len) {
        uint8_t c = s[i];
        if (c == 0u) {
            return 0;
        }
        if (c < 0x80u) {
            i += 1;
        } else if (c >= 0xC2u && c <= 0xDFu) {
            if (i + 1 >= len) {
                return 0;
            }
            if ((s[i + 1] & 0xC0u) != 0x80u) {
                return 0;
            }
            i += 2;
        } else if (c == 0xE0u) {
            if (i + 2 >= len) {
                return 0;
            }
            if (s[i + 1] < 0xA0u || s[i + 1] > 0xBFu || (s[i + 2] & 0xC0u) != 0x80u) {
                return 0;
            }
            i += 3;
        } else if (c >= 0xE1u && c <= 0xECu) {
            if (i + 2 >= len) {
                return 0;
            }
            if ((s[i + 1] & 0xC0u) != 0x80u || (s[i + 2] & 0xC0u) != 0x80u) {
                return 0;
            }
            i += 3;
        } else if (c == 0xEDu) {
            if (i + 2 >= len) {
                return 0;
            }
            if (s[i + 1] < 0x80u || s[i + 1] > 0x9Fu || (s[i + 2] & 0xC0u) != 0x80u) {
                return 0;
            }
            i += 3;
        } else if (c >= 0xEEu && c <= 0xEFu) {
            if (i + 2 >= len) {
                return 0;
            }
            if ((s[i + 1] & 0xC0u) != 0x80u || (s[i + 2] & 0xC0u) != 0x80u) {
                return 0;
            }
            i += 3;
        } else if (c == 0xF0u) {
            if (i + 3 >= len) {
                return 0;
            }
            if (s[i + 1] < 0x90u || s[i + 1] > 0xBFu || (s[i + 2] & 0xC0u) != 0x80u ||
                (s[i + 3] & 0xC0u) != 0x80u) {
                return 0;
            }
            i += 4;
        } else if (c >= 0xF1u && c <= 0xF3u) {
            if (i + 3 >= len) {
                return 0;
            }
            if ((s[i + 1] & 0xC0u) != 0x80u || (s[i + 2] & 0xC0u) != 0x80u ||
                (s[i + 3] & 0xC0u) != 0x80u) {
                return 0;
            }
            i += 4;
        } else if (c == 0xF4u) {
            if (i + 3 >= len) {
                return 0;
            }
            if (s[i + 1] < 0x80u || s[i + 1] > 0x8Fu || (s[i + 2] & 0xC0u) != 0x80u ||
                (s[i + 3] & 0xC0u) != 0x80u) {
                return 0;
            }
            i += 4;
        } else {
            return 0;
        }
    }
    return 1;
}

static inline int wf_is_redacted(const uint8_t *s, size_t len) {
    static const char redacted[] = "<redacted>";
    return len == sizeof(redacted) - 1u && memcmp(s, redacted, sizeof(redacted) - 1u) == 0;
}

/* A usable SSID for scan/current/preferred records: non-empty, strict UTF-8,
 * not the redaction sentinel, and strictly shorter than WF_SSID_CAP. */
static inline int wf_ssid_is_usable(const uint8_t *s, size_t len) {
    if (s == NULL || len == 0 || len >= (size_t)WF_SSID_CAP) {
        return 0;
    }
    if (wf_is_redacted(s, len)) {
        return 0;
    }
    return wf_utf8_valid(s, len);
}

/* BSSIDs are colon-separated hex octets ("aa:bb:cc:dd:ee:ff"). Untrusted text
 * that does not match is treated as unavailable (empty). */
static inline int wf_bssid_text_valid(const char *s, size_t len) {
    if (s == NULL || len != 17u) {
        return 0;
    }
    for (size_t i = 0; i < len; i++) {
        if (i == 2u || i == 5u || i == 8u || i == 11u || i == 14u) {
            if (s[i] != ':') {
                return 0;
            }
        } else {
            char c = s[i];
            int hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
                      (c >= 'A' && c <= 'F');
            if (!hex) {
                return 0;
            }
        }
    }
    return 1;
}

static inline int wf_hex_nibble(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

static inline int wf_parse_bssid_text(const char *s, uint8_t out[6]) {
    if (!wf_bssid_text_valid(s, 17u) || out == NULL) {
        return 0;
    }
    for (size_t i = 0; i < 6u; i++) {
        int hi = wf_hex_nibble(s[i * 3u]);
        int lo = wf_hex_nibble(s[i * 3u + 1u]);
        if (hi < 0 || lo < 0) {
            return 0;
        }
        out[i] = (uint8_t)((hi << 4) | lo);
    }
    return 1;
}

/* NetworkManager's wireless mode defaults to infrastructure when absent. */
static inline int wf_wifi_mode_is_client(const char *mode) {
    return mode == NULL || mode[0] == '\0' || strcmp(mode, "infrastructure") == 0;
}

static inline int wf_error_is_permission(const char *name) {
    if (name == NULL) {
        return 0;
    }
    return strstr(name, "PermissionDenied") != NULL ||
           strstr(name, "AccessDenied") != NULL ||
           strstr(name, "NotAuthorized") != NULL ||
           strstr(name, "NotPrivileged") != NULL ||
           strstr(name, "AuthFailed") != NULL;
}

/* Real NetworkManager state-change reasons. Rollback after a failed join must
 * not undo a user disconnect: device USER_REQUESTED (39) and active connection
 * USER_DISCONNECTED (2) are user actions. Known activation failures such as
 * missing secrets, supplicant failures, timeouts or a missing network remain
 * real failures that justify restoring the previous network. Unknown reasons
 * never justify reconnecting. */
#define WF_NM_DEVICE_REASON_CONFIG_FAILED 4
#define WF_NM_DEVICE_REASON_IP_CONFIG_UNAVAILABLE 5
#define WF_NM_DEVICE_REASON_NO_SECRETS 7
#define WF_NM_DEVICE_REASON_SUPPLICANT_DISCONNECT 8
#define WF_NM_DEVICE_REASON_SUPPLICANT_CONFIG_FAILED 9
#define WF_NM_DEVICE_REASON_SUPPLICANT_FAILED 10
#define WF_NM_DEVICE_REASON_SUPPLICANT_TIMEOUT 11
#define WF_NM_DEVICE_REASON_USER_REQUESTED 39
#define WF_NM_DEVICE_REASON_SSID_NOT_FOUND 53
#define WF_NM_DEVICE_REASON_NEW_ACTIVATION 60

#define WF_NM_ACTIVE_REASON_UNKNOWN 0
#define WF_NM_ACTIVE_REASON_NONE 1
#define WF_NM_ACTIVE_REASON_USER_DISCONNECTED 2
#define WF_NM_ACTIVE_REASON_DEVICE_DISCONNECTED 3
#define WF_NM_ACTIVE_REASON_IP_CONFIG_INVALID 5
#define WF_NM_ACTIVE_REASON_CONNECT_TIMEOUT 6
#define WF_NM_ACTIVE_REASON_SERVICE_START_TIMEOUT 7
#define WF_NM_ACTIVE_REASON_SERVICE_START_FAILED 8
#define WF_NM_ACTIVE_REASON_NO_SECRETS 9
#define WF_NM_ACTIVE_REASON_LOGIN_FAILED 10
#define WF_NM_ACTIVE_REASON_DEPENDENCY_FAILED 12
#define WF_NM_ACTIVE_REASON_DEVICE_REALIZE_FAILED 13
#define WF_NM_ACTIVE_REASON_DEVICE_REMOVED 14

static inline int wf_nm_device_reason_is_failure(uint32_t reason) {
    return reason == WF_NM_DEVICE_REASON_CONFIG_FAILED ||
           reason == WF_NM_DEVICE_REASON_IP_CONFIG_UNAVAILABLE ||
           reason == WF_NM_DEVICE_REASON_NO_SECRETS ||
           reason == WF_NM_DEVICE_REASON_SUPPLICANT_DISCONNECT ||
           reason == WF_NM_DEVICE_REASON_SUPPLICANT_CONFIG_FAILED ||
           reason == WF_NM_DEVICE_REASON_SUPPLICANT_FAILED ||
           reason == WF_NM_DEVICE_REASON_SUPPLICANT_TIMEOUT ||
           reason == WF_NM_DEVICE_REASON_SSID_NOT_FOUND;
}

static inline int wf_nm_active_reason_is_failure(uint32_t reason) {
    return reason == WF_NM_ACTIVE_REASON_IP_CONFIG_INVALID ||
           reason == WF_NM_ACTIVE_REASON_CONNECT_TIMEOUT ||
           reason == WF_NM_ACTIVE_REASON_SERVICE_START_TIMEOUT ||
           reason == WF_NM_ACTIVE_REASON_SERVICE_START_FAILED ||
           reason == WF_NM_ACTIVE_REASON_NO_SECRETS ||
           reason == WF_NM_ACTIVE_REASON_LOGIN_FAILED ||
           reason == WF_NM_ACTIVE_REASON_DEPENDENCY_FAILED ||
           reason == WF_NM_ACTIVE_REASON_DEVICE_REALIZE_FAILED ||
           reason == WF_NM_ACTIVE_REASON_DEVICE_REMOVED;
}

static inline int wf_rollback_reasons_allow(uint32_t device_reason,
                                            int have_device_reason,
                                            uint32_t active_reason,
                                            int have_active_reason) {
    if ((have_device_reason &&
         device_reason == WF_NM_DEVICE_REASON_USER_REQUESTED) ||
        (have_active_reason &&
         active_reason == WF_NM_ACTIVE_REASON_USER_DISCONNECTED)) {
        return 0;
    }
    if (have_device_reason && wf_nm_device_reason_is_failure(device_reason)) {
        return 1;
    }
    if (have_active_reason && wf_nm_active_reason_is_failure(active_reason)) {
        return 1;
    }
    return 0;
}

/* Rollback after a failed join may reactivate the previous saved connection
 * only for a known activation failure reason, when the adapter is disconnected
 * or failed, or its active connection is still Whyfy's own attempt and is not
 * already activated. A user disconnect and an unknown reason never allow it;
 * an activated connection (including the target) is never overridden. */
static inline int wf_rollback_allowed(uint32_t dev_state, int active_is_own,
                                      int active_is_prev, int reason_allows) {
    if (!reason_allows) {
        return 0;
    }
    if (dev_state == WF_NM_DEVICE_STATE_ACTIVATED) {
        return 0;
    }
    if (active_is_prev) {
        return 0;
    }
    if (dev_state == WF_NM_DEVICE_STATE_DISCONNECTED ||
        dev_state == WF_NM_DEVICE_STATE_FAILED) {
        return 1;
    }
    return active_is_own ? 1 : 0;
}

/* True while a join is still pending and the adapter has moved to a
 * connection that is neither Whyfy's attempt nor the connection that was
 * active before the join started (for example the user picked a third
 * network). */
static inline int wf_join_takeover(uint32_t dev_state, int active_is_own,
                                   int active_is_prev) {
    if (active_is_own || active_is_prev) {
        return 0;
    }
    if (dev_state == WF_NM_DEVICE_STATE_DISCONNECTED ||
        dev_state == WF_NM_DEVICE_STATE_FAILED) {
        return 0;
    }
    return 1;
}

#endif /* WHYFY_LINUX_WIFI_LOGIC_H */
