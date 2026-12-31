/*
 * Windows Wi-Fi backend for the wf_* contract in native/whyfy.h.
 *
 * Uses the Native WLAN API (wlanapi) on Windows 10 and 11:
 *   - scans: WlanScan + ACM notifications with a 4-5 s timeout, then
 *     WlanGetNetworkBssList for dBm values on one scale;
 *   - current connection: WlanQueryInterface(current_connection/rssi);
 *   - saved networks: WlanGetProfileList + WlanGetProfile (never requesting
 *     plaintext keys) and matching the SSID inside the profile XML, because a
 *     profile name does not have to equal the SSID;
 *   - join: WlanConnect with the existing profile, verified by querying the
 *     current connection for the target SSID.
 *
 * Windows 11 24H2+ refuses affected WLAN calls with ERROR_ACCESS_DENIED when
 * Location access is not granted. Microsoft documents the affected calls and
 * the Settings URI here:
 *   https://learn.microsoft.com/en-us/windows/win32/nativewifi/wi-fi-access-location-changes
 *     (updated 2025-06-06; affected Win32 calls: WlanGetAvailableNetworkList,
 *      WlanGetNetworkBssList, WlanQueryInterface(current_connection), WlanScan;
 *      Settings URI "ms-settings:privacy-location")
 *   https://learn.microsoft.com/en-us/windows/win32/api/wlanapi/nf-wlanapi-wlanscan
 *     (updated 2025-09-21; scan notifications and 4 s driver budget)
 *   https://learn.microsoft.com/en-us/windows/win32/api/wlanapi/nf-wlanapi-wlangetnetworkbsslist
 *   https://learn.microsoft.com/en-us/windows/win32/api/wlanapi/nf-wlanapi-wlanqueryinterface
 *   https://learn.microsoft.com/en-us/windows/win32/api/wlanapi/nf-wlanapi-wlangetprofile
 *   https://learn.microsoft.com/en-us/windows/win32/api/wlanapi/nf-wlanapi-wlanconnect
 * ERROR_ACCESS_DENIED from those affected calls maps to WF_LOCATION_DENIED.
 * A missing WLAN service or adapter is never treated as denied consent.
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include "wifi_internal.h"
#include "../whyfy.h"

#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#ifndef ERROR_NDIS_DOT11_POWER_STATE_INVALID
#define ERROR_NDIS_DOT11_POWER_STATE_INVALID ((DWORD)0x80342002UL)
#endif
#ifndef RPC_S_SERVER_UNAVAILABLE
#define RPC_S_SERVER_UNAVAILABLE 1722L
#endif
#ifndef RPC_S_CALL_FAILED
#define RPC_S_CALL_FAILED 1726L
#endif
#ifndef RPC_S_CALL_FAILED_DNE
#define RPC_S_CALL_FAILED_DNE 1727L
#endif
#ifndef ERROR_CONNECTION_UNAVAIL
#define ERROR_CONNECTION_UNAVAIL 1201L
#endif

#define WF_SCAN_TIMEOUT_MS 5000u
#define WF_JOIN_TIMEOUT_MS 10000u
#define WF_JOIN_POLL_MS 200u
#define WF_LOCATION_RECHECK_MS 5000u

/* ------------------------------------------------------------------------- */
/* Function table and test hooks                                              */
/* ------------------------------------------------------------------------- */

static const WfWlanOps g_real_ops = {
    WlanOpenHandle,
    WlanCloseHandle,
    WlanFreeMemory,
    WlanEnumInterfaces,
    WlanQueryInterface,
    WlanScan,
    WlanGetNetworkBssList,
    WlanRegisterNotification,
    WlanGetProfileList,
    WlanGetProfile,
    WlanConnect,
};

#ifdef WF_WIFI_TEST
static const WfWlanOps *volatile g_ops_override = NULL;
#endif
static SRWLOCK g_config_lock = SRWLOCK_INIT;
static uint32_t g_scan_timeout_ms = WF_SCAN_TIMEOUT_MS;
static uint32_t g_join_timeout_ms = WF_JOIN_TIMEOUT_MS;
static uint32_t g_join_poll_ms = WF_JOIN_POLL_MS;
static uint32_t g_location_recheck_ms = WF_LOCATION_RECHECK_MS;

static const WfWlanOps *current_ops(void) {
#ifdef WF_WIFI_TEST
    const WfWlanOps *ops = g_ops_override;
    return ops != NULL ? ops : &g_real_ops;
#else
    return &g_real_ops;
#endif
}

#ifdef WF_WIFI_TEST
const WfWlanOps *wf_wifi_test_real_ops(void) {
    return &g_real_ops;
}

void wf_wifi_test_set_ops(const WfWlanOps *ops) {
    g_ops_override = ops;
}

void wf_wifi_test_set_timeouts(uint32_t scan_timeout_ms, uint32_t join_timeout_ms,
                               uint32_t join_poll_ms, uint32_t location_recheck_ms) {
    AcquireSRWLockExclusive(&g_config_lock);
    g_scan_timeout_ms = scan_timeout_ms;
    g_join_timeout_ms = join_timeout_ms;
    g_join_poll_ms = join_poll_ms == 0 ? 1u : join_poll_ms;
    g_location_recheck_ms = location_recheck_ms;
    ReleaseSRWLockExclusive(&g_config_lock);
}
#endif

/* ------------------------------------------------------------------------- */
/* Small helpers                                                              */
/* ------------------------------------------------------------------------- */

static int is_utf8(const uint8_t *s, size_t len) {
    size_t i = 0;
    while (i < len) {
        uint8_t c = s[i++];
        if (c < 0x80u) {
            continue;
        }
        uint32_t cp = 0;
        int need = 0;
        if ((c & 0xE0u) == 0xC0u) {
            cp = c & 0x1Fu;
            need = 1;
            if (cp < 2u) {
                return 0;
            }
        } else if ((c & 0xF0u) == 0xE0u) {
            cp = c & 0x0Fu;
            need = 2;
        } else if ((c & 0xF8u) == 0xF0u) {
            cp = c & 0x07u;
            need = 3;
            if (cp > 4u) {
                return 0;
            }
        } else {
            return 0;
        }
        if (i + (size_t)need > len) {
            return 0;
        }
        for (int k = 0; k < need; ++k) {
            uint8_t b = s[i++];
            if ((b & 0xC0u) != 0x80u) {
                return 0;
            }
            cp = (cp << 6) | (uint32_t)(b & 0x3Fu);
        }
        if (need == 1 && cp < 0x80u) {
            return 0;
        }
        if (need == 2 && cp < 0x800u) {
            return 0;
        }
        if (need == 3 && (cp < 0x10000u || cp > 0x10FFFFu)) {
            return 0;
        }
        if (cp >= 0xD800u && cp <= 0xDFFFu) {
            return 0;
        }
    }
    return 1;
}

static int ssid_usable(const uint8_t *ssid, size_t len) {
    if (ssid == NULL || len == 0 || len >= WF_SSID_CAP) {
        return 0;
    }
    if (len == 10 && memcmp(ssid, "<redacted>", 10) == 0) {
        return 0;
    }
    return is_utf8(ssid, len);
}

static int is_no_service_error(DWORD err) {
    return err == ERROR_SERVICE_NOT_ACTIVE || err == ERROR_SERVICE_DISABLED ||
           err == ERROR_NOT_SUPPORTED || err == ERROR_NOT_FOUND ||
           err == ERROR_INVALID_HANDLE || err == ERROR_CONNECTION_UNAVAIL ||
           err == RPC_S_SERVER_UNAVAILABLE || err == RPC_S_CALL_FAILED ||
           err == RPC_S_CALL_FAILED_DNE;
}

static int32_t map_phy(DOT11_PHY_TYPE phy) {
    switch (phy) {
        case dot11_phy_type_ofdm:
            return WF_PHY_11A;
        case dot11_phy_type_dsss:
        case dot11_phy_type_hrdsss:
            return WF_PHY_11B;
        case dot11_phy_type_erp:
            return WF_PHY_11G;
        case dot11_phy_type_ht:
            return WF_PHY_11N;
        case dot11_phy_type_vht:
            return WF_PHY_11AC;
        case 10: /* dot11_phy_type_he (802.11ax) */
            return WF_PHY_11AX;
        default:
            return WF_PHY_UNKNOWN;
    }
}

static uint32_t format_bssid(const UCHAR mac[6], uint8_t *out) {
    static const char hex[] = "0123456789abcdef";
    uint32_t p = 0;
    for (int i = 0; i < 6; ++i) {
        if (i > 0) {
            out[p++] = ':';
        }
        out[p++] = (uint8_t)hex[(mac[i] >> 4) & 0x0Fu];
        out[p++] = (uint8_t)hex[mac[i] & 0x0Fu];
    }
    return p;
}

static int32_t security_from_attributes(const WLAN_SECURITY_ATTRIBUTES *sec) {
    if (sec == NULL) {
        return WF_SECURITY_UNKNOWN;
    }
    if (!sec->bSecurityEnabled) {
        return WF_SECURITY_OPEN;
    }
    int auth = (int)sec->dot11AuthAlgorithm;
    int cipher = (int)sec->dot11CipherAlgorithm;
    switch (auth) {
        case 8:  /* WPA3_ENT_192 / deprecated WPA3 */
        case 11: /* WPA3_ENT */
            return WF_SECURITY_WPA3_ENTERPRISE;
        case 9: /* WPA3_SAE */
            return WF_SECURITY_WPA3;
        case 10: /* OWE */
            return WF_SECURITY_OWE;
        case 7: /* RSNA_PSK */
            return WF_SECURITY_WPA2;
        case 6: /* RSNA (802.1X) */
            return WF_SECURITY_WPA2_ENTERPRISE;
        case 4: /* WPA_PSK */
            return WF_SECURITY_WPA;
        case 3: /* WPA (802.1X) */
            return WF_SECURITY_WPA_ENTERPRISE;
        case 2: /* 802.11 shared key */
            return WF_SECURITY_WEP;
        case 1: /* 802.11 open */
            if (cipher == (int)DOT11_CIPHER_ALGO_WEP40 ||
                cipher == (int)DOT11_CIPHER_ALGO_WEP104 ||
                cipher == (int)DOT11_CIPHER_ALGO_WEP) {
                return WF_SECURITY_WEP;
            }
            return WF_SECURITY_UNKNOWN;
        default:
            return WF_SECURITY_UNKNOWN;
    }
}

/* Parse an RSN IE body (after id/length). Returns 1 when an AKM was mapped. */
static int security_from_rsn(const uint8_t *p, size_t len, int32_t *out) {
    if (len < 6) {
        return 0;
    }
    size_t pos = 6; /* version (2) + group cipher (4) */
    if (pos + 2 > len) {
        return 0;
    }
    uint16_t pairwise = (uint16_t)(p[pos] | ((uint16_t)p[pos + 1] << 8));
    pos += 2;
    if ((size_t)pairwise * 4u > len - pos) {
        return 0;
    }
    pos += (size_t)pairwise * 4u;
    if (pos + 2 > len) {
        return 0;
    }
    uint16_t akm_count = (uint16_t)(p[pos] | ((uint16_t)p[pos + 1] << 8));
    pos += 2;
    if ((size_t)akm_count * 4u > len - pos) {
        return 0;
    }
    int found = 0, owe = 0, sae = 0, wpa3_ent = 0, ent = 0, psk = 0;
    for (uint16_t i = 0; i < akm_count; ++i) {
        const uint8_t *s = p + pos + (size_t)i * 4u;
        if (s[0] == 0x00 && s[1] == 0x0F && s[2] == 0xAC) {
            found = 1;
            switch (s[3]) {
                case 18:
                case 19:
                    owe = 1;
                    break;
                case 8:
                case 9:
                    sae = 1;
                    break;
                case 5:
                case 20:
                case 21:
                    wpa3_ent = 1;
                    break;
                case 1:
                case 3:
                    ent = 1;
                    break;
                case 2:
                case 4:
                case 6:
                    psk = 1;
                    break;
                default:
                    break;
            }
        }
    }
    if (!found) {
        return 0;
    }
    if (owe) {
        *out = WF_SECURITY_OWE;
    } else if (sae) {
        *out = WF_SECURITY_WPA3;
    } else if (wpa3_ent) {
        *out = WF_SECURITY_WPA3_ENTERPRISE;
    } else if (ent) {
        *out = WF_SECURITY_WPA2_ENTERPRISE;
    } else if (psk) {
        *out = WF_SECURITY_WPA2;
    } else {
        return 0;
    }
    return 1;
}

static int security_from_wpa(const uint8_t *p, size_t len, int32_t *out) {
    if (len < 12) {
        return 0;
    }
    if (!(p[0] == 0x00 && p[1] == 0x50 && p[2] == 0xF2 && p[3] == 0x01)) {
        return 0;
    }
    size_t pos = 10; /* OUI+type (4), version (2), group cipher (4) */
    uint16_t unicast = (uint16_t)(p[pos] | ((uint16_t)p[pos + 1] << 8));
    pos += 2;
    if ((size_t)unicast * 4u > len - pos) {
        return 0;
    }
    pos += (size_t)unicast * 4u;
    if (pos + 2 > len) {
        return 0;
    }
    uint16_t akm_count = (uint16_t)(p[pos] | ((uint16_t)p[pos + 1] << 8));
    pos += 2;
    if ((size_t)akm_count * 4u > len - pos) {
        return 0;
    }
    int found = 0, ent = 0, psk = 0;
    for (uint16_t i = 0; i < akm_count; ++i) {
        const uint8_t *s = p + pos + (size_t)i * 4u;
        if (s[0] == 0x00 && s[1] == 0x50 && s[2] == 0xF2) {
            found = 1;
            if (s[3] == 1) {
                ent = 1;
            } else if (s[3] == 2) {
                psk = 1;
            }
        }
    }
    if (!found) {
        return 0;
    }
    if (ent) {
        *out = WF_SECURITY_WPA_ENTERPRISE;
    } else if (psk) {
        *out = WF_SECURITY_WPA;
    } else {
        return 0;
    }
    return 1;
}

static int32_t security_from_bss(const WLAN_BSS_ENTRY *entry) {
    int privacy = (entry->usCapabilityInformation & 0x0010u) != 0;
    int have_rsn = 0;
    int32_t rsn_sec = WF_SECURITY_UNKNOWN;
    int have_wpa = 0;
    int32_t wpa_sec = WF_SECURITY_UNKNOWN;
    const uint8_t *ies = NULL;
    size_t ielen = 0;
    if (entry->ulIeSize > 0 && entry->ulIeOffset > 0) {
        ies = (const uint8_t *)entry + entry->ulIeOffset;
        ielen = entry->ulIeSize;
        if (ielen > 2324u) {
            ielen = 2324u;
        }
    }
    if (ies != NULL) {
        size_t pos = 0;
        while (pos + 2u <= ielen) {
            uint8_t id = ies[pos];
            uint8_t l = ies[pos + 1];
            pos += 2u;
            if ((size_t)l > ielen - pos) {
                break;
            }
            if (id == 48u) {
                have_rsn = 1;
                int32_t mapped = WF_SECURITY_UNKNOWN;
                if (security_from_rsn(ies + pos, l, &mapped)) {
                    rsn_sec = mapped;
                }
            } else if (id == 221u) {
                int32_t mapped = WF_SECURITY_UNKNOWN;
                if (security_from_wpa(ies + pos, l, &mapped)) {
                    have_wpa = 1;
                    wpa_sec = mapped;
                } else if (l >= 4u && ies[pos] == 0x00 && ies[pos + 1] == 0x50 &&
                           ies[pos + 2] == 0xF2 && ies[pos + 3] == 0x01) {
                    have_wpa = 1;
                }
            }
            pos += l;
        }
    }
    if (have_rsn) {
        return rsn_sec;
    }
    if (have_wpa) {
        return wpa_sec;
    }
    if (privacy) {
        return WF_SECURITY_WEP;
    }
    return WF_SECURITY_OPEN;
}

static int is_ws(wchar_t c) {
    return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n';
}

static const wchar_t *find_tag_open(const wchar_t *start, const wchar_t *end,
                                    const wchar_t *name) {
    if (start == NULL || end == NULL || start >= end) {
        return NULL;
    }
    size_t n = wcslen(name);
    const wchar_t *p = start;
    while (p < end) {
        const wchar_t *lt = wmemchr(p, L'<', (size_t)(end - p));
        if (lt == NULL) {
            return NULL;
        }
        const wchar_t *q = lt + 1;
        if (q + n <= end && wmemcmp(q, name, n) == 0) {
            wchar_t after = (q + n < end) ? q[n] : L'\0';
            if (after == L'>' || after == L'/' || is_ws(after)) {
                return lt;
            }
        }
        p = lt + 1;
    }
    return NULL;
}

static const wchar_t *find_tag_close(const wchar_t *start, const wchar_t *end,
                                     const wchar_t *name) {
    if (start == NULL || end == NULL) {
        return NULL;
    }
    size_t n = wcslen(name);
    const wchar_t *p = start;
    while (p + n + 2 <= end) {
        const wchar_t *lt = wmemchr(p, L'<', (size_t)(end - p));
        if (lt == NULL) {
            return NULL;
        }
        if (lt + 1 < end && lt[1] == L'/' && lt + 2 + n <= end &&
            wmemcmp(lt + 2, name, n) == 0) {
            const wchar_t *after = lt + 2 + n;
            if (after < end) {
                const wchar_t *gt = wmemchr(after, L'>', (size_t)(end - after));
                if (gt != NULL) {
                    return lt;
                }
            }
            return NULL;
        }
        p = lt + 1;
    }
    return NULL;
}

static int element_content(const wchar_t *start, const wchar_t *end, const wchar_t *name,
                           const wchar_t **content_start, const wchar_t **content_end) {
    const wchar_t *open = find_tag_open(start, end, name);
    if (open == NULL) {
        return 0;
    }
    const wchar_t *gt = wmemchr(open, L'>', (size_t)(end - open));
    if (gt == NULL) {
        return 0;
    }
    if (gt > open && gt[-1] == L'/') {
        return 0;
    }
    const wchar_t *close = find_tag_close(gt + 1, end, name);
    if (close == NULL) {
        return 0;
    }
    *content_start = gt + 1;
    *content_end = close;
    return 1;
}

static int hex_value(wchar_t c) {
    if (c >= L'0' && c <= L'9') {
        return (int)(c - L'0');
    }
    if (c >= L'a' && c <= L'f') {
        return (int)(c - L'a') + 10;
    }
    if (c >= L'A' && c <= L'F') {
        return (int)(c - L'A') + 10;
    }
    return -1;
}

/* Decode the XML text content of <name> into UTF-16. Returns length or -1. */
static int decode_xml_text(const wchar_t *s, const wchar_t *e, wchar_t *out, size_t cap) {
    size_t n = 0;
    for (const wchar_t *p = s; p < e;) {
        wchar_t c = *p++;
        if (c == L'&') {
            const wchar_t *semi = wmemchr(p, L';', (size_t)(e - p));
            if (semi == NULL) {
                return -1;
            }
            size_t elen = (size_t)(semi - p);
            if (elen == 3 && wmemcmp(p, L"amp", 3) == 0) {
                c = L'&';
            } else if (elen == 2 && wmemcmp(p, L"lt", 2) == 0) {
                c = L'<';
            } else if (elen == 2 && wmemcmp(p, L"gt", 2) == 0) {
                c = L'>';
            } else if (elen == 4 && wmemcmp(p, L"quot", 4) == 0) {
                c = L'"';
            } else if (elen == 4 && wmemcmp(p, L"apos", 4) == 0) {
                c = L'\'';
            } else if (elen >= 2 && p[0] == L'#') {
                uint32_t cp = 0;
                int ok = 1;
                if (p[1] == L'x' || p[1] == L'X') {
                    if (elen == 2) {
                        ok = 0;
                    }
                    for (size_t i = 2; i < elen && ok; ++i) {
                        int v = hex_value(p[i]);
                        if (v < 0) {
                            ok = 0;
                        } else {
                            cp = cp * 16u + (uint32_t)v;
                            if (cp > 0x10FFFFu) {
                                ok = 0;
                            }
                        }
                    }
                } else {
                    for (size_t i = 1; i < elen && ok; ++i) {
                        if (p[i] < L'0' || p[i] > L'9') {
                            ok = 0;
                        } else {
                            cp = cp * 10u + (uint32_t)(p[i] - L'0');
                            if (cp > 0x10FFFFu) {
                                ok = 0;
                            }
                        }
                    }
                }
                if (!ok || cp == 0 || (cp >= 0xD800u && cp <= 0xDFFFu)) {
                    return -1;
                }
                if (cp <= 0xFFFFu) {
                    if (n >= cap) {
                        return -1;
                    }
                    out[n++] = (wchar_t)cp;
                } else {
                    cp -= 0x10000u;
                    if (n + 2u > cap) {
                        return -1;
                    }
                    out[n++] = (wchar_t)(0xD800u + (cp >> 10));
                    out[n++] = (wchar_t)(0xDC00u + (cp & 0x3FFu));
                }
                p = semi + 1;
                continue;
            } else {
                return -1;
            }
            p = semi + 1;
        }
        if (n >= cap) {
            return -1;
        }
        out[n++] = c;
    }
    if (n == 0 || n > 32u) {
        return -1;
    }
    return (int)n;
}

/* Iterate sibling elements named `name` inside [start, end). */
static int next_element_content(const wchar_t *start, const wchar_t *end, const wchar_t *name,
                                const wchar_t **content_start, const wchar_t **content_end,
                                const wchar_t **after) {
    const wchar_t *p = start;
    while (p < end) {
        const wchar_t *open = find_tag_open(p, end, name);
        if (open == NULL) {
            return 0;
        }
        const wchar_t *gt = wmemchr(open, L'>', (size_t)(end - open));
        if (gt == NULL) {
            return 0;
        }
        if (gt > open && gt[-1] == L'/') {
            p = gt + 1;
            continue;
        }
        const wchar_t *close = find_tag_close(gt + 1, end, name);
        if (close == NULL) {
            return 0;
        }
        const wchar_t *close_gt = wmemchr(close, L'>', (size_t)(end - close));
        if (close_gt == NULL) {
            return 0;
        }
        *content_start = gt + 1;
        *content_end = close;
        *after = close_gt + 1;
        return 1;
    }
    return 0;
}

/* Extract one SSID element's bytes (hex first, then name). Max 32 bytes. */
static int parse_ssid_element(const wchar_t *ssid_s, const wchar_t *ssid_e,
                              uint8_t *out, size_t *out_len) {
    const wchar_t *hex_s = NULL, *hex_e = NULL;
    if (element_content(ssid_s, ssid_e, L"hex", &hex_s, &hex_e)) {
        while (hex_s < hex_e && is_ws(*hex_s)) {
            ++hex_s;
        }
        while (hex_e > hex_s && is_ws(hex_e[-1])) {
            --hex_e;
        }
        size_t chars = (size_t)(hex_e - hex_s);
        if (chars == 0 || (chars & 1u) != 0) {
            return 0;
        }
        size_t bytes = chars / 2u;
        if (bytes == 0 || bytes > 32u || bytes >= WF_SSID_CAP) {
            return 0;
        }
        for (size_t i = 0; i < bytes; ++i) {
            int hi = hex_value(hex_s[i * 2u]);
            int lo = hex_value(hex_s[i * 2u + 1u]);
            if (hi < 0 || lo < 0) {
                return 0;
            }
            out[i] = (uint8_t)((hi << 4) | lo);
        }
        *out_len = bytes;
        return 1;
    }
    const wchar_t *name_s = NULL, *name_e = NULL;
    if (element_content(ssid_s, ssid_e, L"name", &name_s, &name_e)) {
        wchar_t text[128];
        int wlen = decode_xml_text(name_s, name_e, text, 127u);
        if (wlen <= 0) {
            return 0;
        }
        char utf8[WF_SSID_CAP];
        int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, wlen, utf8,
                                    (int)sizeof(utf8), NULL, NULL);
        /* Windows SSIDs are at most 32 bytes, including name-only profiles. */
        if (n <= 0 || n > 32) {
            return 0;
        }
        memcpy(out, utf8, (size_t)n);
        *out_len = (size_t)n;
        return 1;
    }
    return 0;
}

static DOT11_BSS_TYPE parse_profile_connection_type(const wchar_t *xml, const wchar_t *end) {
    DOT11_BSS_TYPE type = dot11_BSS_type_infrastructure;
    const wchar_t *ct_s = NULL, *ct_e = NULL;
    if (element_content(xml, end, L"connectionType", &ct_s, &ct_e)) {
        while (ct_s < ct_e && is_ws(*ct_s)) {
            ++ct_s;
        }
        while (ct_e > ct_s && is_ws(ct_e[-1])) {
            --ct_e;
        }
        if ((size_t)(ct_e - ct_s) == 4 && wmemcmp(ct_s, L"IBSS", 4) == 0) {
            type = dot11_BSS_type_independent;
        }
    }
    return type;
}

/* Visit every usable SSID in every SSIDConfig element of a profile.
 * SSIDPrefix entries are intentionally not supported. */
static void parse_profile_ssids(const wchar_t *xml, const wchar_t *end,
                                int (*cb)(void *ctx, const uint8_t *ssid, size_t len),
                                void *cbctx) {
    const wchar_t *cfg_cursor = xml;
    const wchar_t *cfg_s = NULL, *cfg_e = NULL, *cfg_after = NULL;
    while (next_element_content(cfg_cursor, end, L"SSIDConfig", &cfg_s, &cfg_e, &cfg_after)) {
        const wchar_t *ssid_cursor = cfg_s;
        const wchar_t *ssid_s = NULL, *ssid_e = NULL, *ssid_after = NULL;
        while (next_element_content(ssid_cursor, cfg_e, L"SSID", &ssid_s, &ssid_e,
                                    &ssid_after)) {
            uint8_t ssid[WF_SSID_CAP];
            size_t len = 0;
            if (parse_ssid_element(ssid_s, ssid_e, ssid, &len) && ssid_usable(ssid, len)) {
                if (cb(cbctx, ssid, len) != 0) {
                    return;
                }
            }
            ssid_cursor = ssid_after;
        }
        cfg_cursor = cfg_after;
    }
}

/* ------------------------------------------------------------------------- */
/* Location permission (Windows 11 24H2+ precise-location consent)            */
/* ------------------------------------------------------------------------- */

/*
 * Probing runs on a background thread so a Windows consent prompt or a slow
 * WLAN call can never block the main thread. While not granted we re-probe
 * about every 5 s; while granted, successful affected calls refresh the timer
 * and a throttled probe notices revocation when the app is idle/disconnected.
 */
static SRWLOCK g_loc_lock = SRWLOCK_INIT;
static int g_loc_initialized = 0;
static int32_t g_loc_status = WF_LOCATION_UNKNOWN;
static ULONGLONG g_loc_last_probe = 0;
static uint64_t g_loc_generation = 0;
static int g_loc_probe_wanted = 0;
static int g_loc_probe_running = 0;
#ifdef WF_WIFI_TEST
static int g_test_fail_probe_thread = 0;
#endif
static HANDLE g_loc_probe_thread = NULL;

typedef struct {
    const WfWlanOps *ops;
    uint64_t generation;
} LocationProbeContext;

static uint32_t location_recheck_snapshot(void) {
    AcquireSRWLockShared(&g_config_lock);
    uint32_t ms = g_location_recheck_ms;
    ReleaseSRWLockShared(&g_config_lock);
    return ms;
}

/* Query current_connection on every adapter; any ERROR_ACCESS_DENIED means
 * precise-location consent is missing. Missing service/adapter is not denial. */
static int32_t probe_location(const WfWlanOps *ops) {
    HANDLE handle = NULL;
    DWORD negotiated = 0;
    DWORD r = ops->open_handle(2u, NULL, &negotiated, &handle);
    if (r != ERROR_SUCCESS || handle == NULL) {
        if (handle != NULL) {
            ops->close_handle(handle, NULL);
        }
        return WF_LOCATION_WHEN_IN_USE;
    }
    int denied = 0;
    WLAN_INTERFACE_INFO_LIST *list = NULL;
    r = ops->enum_interfaces(handle, NULL, &list);
    if (r == ERROR_SUCCESS && list != NULL) {
        for (DWORD i = 0; i < list->dwNumberOfItems; ++i) {
            GUID guid = list->InterfaceInfo[i].InterfaceGuid;
            DWORD size = 0;
            PVOID data = NULL;
            DWORD qr = ops->query_interface(handle, &guid,
                                            wlan_intf_opcode_current_connection, NULL,
                                            &size, &data, NULL);
            if (qr == ERROR_ACCESS_DENIED) {
                denied = 1;
            }
            if (data != NULL) {
                ops->free_memory(data);
            }
        }
    }
    if (list != NULL) {
        ops->free_memory(list);
    }
    ops->close_handle(handle, NULL);
    return denied ? WF_LOCATION_DENIED : WF_LOCATION_WHEN_IN_USE;
}

static DWORD WINAPI location_probe_worker(LPVOID param) {
    LocationProbeContext *ctx = (LocationProbeContext *)param;
    const WfWlanOps *ops = ctx->ops;
    uint64_t generation = ctx->generation;
    free(ctx);
    int32_t status = probe_location(ops);
    AcquireSRWLockExclusive(&g_loc_lock);
    if (g_loc_initialized && g_loc_generation == generation) {
        g_loc_status = status;
        g_loc_last_probe = GetTickCount64();
        g_loc_generation++;
    }
    g_loc_probe_running = 0;
    ReleaseSRWLockExclusive(&g_loc_lock);
    return 0;
}

static void location_maybe_start_probe_locked(uint32_t recheck_ms) {
    if (!g_loc_initialized || g_loc_probe_running) {
        return;
    }
    ULONGLONG now = GetTickCount64();
    int due = g_loc_probe_wanted || g_loc_last_probe == 0 ||
              now - g_loc_last_probe >= (ULONGLONG)recheck_ms;
    if (!due) {
        return;
    }
    if (g_loc_probe_thread != NULL) {
        CloseHandle(g_loc_probe_thread);
        g_loc_probe_thread = NULL;
    }
    LocationProbeContext *ctx = (LocationProbeContext *)malloc(sizeof(*ctx));
    if (ctx == NULL) {
        return;
    }
    ctx->ops = current_ops();
    ctx->generation = g_loc_generation;
    g_loc_probe_running = 1;
    HANDLE thread = NULL;
#ifdef WF_WIFI_TEST
    if (g_test_fail_probe_thread > 0) {
        g_test_fail_probe_thread--;
    } else {
        thread = CreateThread(NULL, 0, location_probe_worker, ctx, 0, NULL);
    }
#else
    thread = CreateThread(NULL, 0, location_probe_worker, ctx, 0, NULL);
#endif
    if (thread == NULL) {
        /* Keep a pending request so the next status call tries again. */
        free(ctx);
        g_loc_probe_running = 0;
        return;
    }
    g_loc_probe_wanted = 0;
    g_loc_probe_thread = thread;
}

static void location_mark_denied(void) {
    AcquireSRWLockExclusive(&g_loc_lock);
    if (g_loc_initialized) {
        g_loc_status = WF_LOCATION_DENIED;
        g_loc_last_probe = GetTickCount64();
        g_loc_generation++;
    }
    ReleaseSRWLockExclusive(&g_loc_lock);
}

static void location_note_allowed(void) {
    AcquireSRWLockExclusive(&g_loc_lock);
    if (g_loc_initialized) {
        g_loc_status = WF_LOCATION_WHEN_IN_USE;
        g_loc_last_probe = GetTickCount64();
        g_loc_generation++;
    }
    ReleaseSRWLockExclusive(&g_loc_lock);
}

#ifdef WF_WIFI_TEST
void wf_wifi_test_fail_probe_thread(int fail_next) {
    AcquireSRWLockExclusive(&g_loc_lock);
    g_test_fail_probe_thread = fail_next;
    ReleaseSRWLockExclusive(&g_loc_lock);
}
#endif

void wf_location_note_settings_opened(void) {
    AcquireSRWLockExclusive(&g_loc_lock);
    if (g_loc_initialized) {
        g_loc_probe_wanted = 1;
    }
    ReleaseSRWLockExclusive(&g_loc_lock);
}

void wf_location_init(void) {
    AcquireSRWLockExclusive(&g_loc_lock);
    if (!g_loc_initialized) {
        g_loc_initialized = 1;
        g_loc_status = WF_LOCATION_UNKNOWN;
        g_loc_last_probe = 0;
        g_loc_probe_wanted = 0;
        g_loc_generation++;
    }
    ReleaseSRWLockExclusive(&g_loc_lock);
}

void wf_location_request(void) {
    uint32_t recheck_ms = location_recheck_snapshot();
    AcquireSRWLockExclusive(&g_loc_lock);
    if (!g_loc_initialized) {
        g_loc_initialized = 1;
        g_loc_status = WF_LOCATION_UNKNOWN;
        g_loc_last_probe = 0;
        g_loc_probe_wanted = 0;
        g_loc_generation++;
    }
    g_loc_probe_wanted = 1;
    location_maybe_start_probe_locked(recheck_ms);
    ReleaseSRWLockExclusive(&g_loc_lock);
}

int32_t wf_location_status(void) {
    uint32_t recheck_ms = location_recheck_snapshot();
    AcquireSRWLockExclusive(&g_loc_lock);
    if (!g_loc_initialized) {
        ReleaseSRWLockExclusive(&g_loc_lock);
        return WF_LOCATION_UNKNOWN;
    }
    location_maybe_start_probe_locked(recheck_ms);
    int32_t status = g_loc_status;
    ReleaseSRWLockExclusive(&g_loc_lock);
    return status;
}

/* ------------------------------------------------------------------------- */
/* Interface selection and queries                                            */
/* ------------------------------------------------------------------------- */

typedef struct {
    GUID guid;
    WCHAR description[256];
    WLAN_INTERFACE_STATE state;
} IfaceInfo;

static void copy_iface_info(IfaceInfo *out, const WLAN_INTERFACE_INFO *in) {
    out->guid = in->InterfaceGuid;
    size_t n = 0;
    while (n < 255u && in->strInterfaceDescription[n] != L'\0') {
        ++n;
    }
    memcpy(out->description, in->strInterfaceDescription, n * sizeof(WCHAR));
    out->description[n] = L'\0';
    out->state = in->isState;
}

static int state_rank(WLAN_INTERFACE_STATE state) {
    switch (state) {
        case wlan_interface_state_connected:
            return 500;
        case wlan_interface_state_associating:
        case wlan_interface_state_authenticating:
        case wlan_interface_state_discovering:
        case wlan_interface_state_disconnecting:
            return 400;
        case wlan_interface_state_disconnected:
            return 300;
        case wlan_interface_state_ad_hoc_network_formed:
            return 250;
        case wlan_interface_state_not_ready:
            return 100;
        default:
            return 0;
    }
}

/* 1 radio on, 0 radio off, -1 unknown/unavailable. */
static int query_radio_state(const WfWlanOps *ops, HANDLE handle, const GUID *guid) {
    DWORD size = 0;
    PVOID data = NULL;
    DWORD r = ops->query_interface(handle, guid, wlan_intf_opcode_radio_state, NULL,
                                   &size, &data, NULL);
    if (r != ERROR_SUCCESS || data == NULL) {
        if (data != NULL) {
            ops->free_memory(data);
        }
        return -1;
    }
    const WLAN_RADIO_STATE *rs = (const WLAN_RADIO_STATE *)data;
    DWORD n = rs->dwNumberOfPhys;
    if (n > (DWORD)WLAN_MAX_PHY_INDEX) {
        n = (DWORD)WLAN_MAX_PHY_INDEX;
    }
    int any_on = 0, any_off = 0;
    for (DWORD i = 0; i < n; ++i) {
        const WLAN_PHY_RADIO_STATE *p = &rs->PhyRadioState[i];
        if (p->dot11SoftwareRadioState == dot11_radio_state_off ||
            p->dot11HardwareRadioState == dot11_radio_state_off) {
            any_off = 1;
        } else if (p->dot11SoftwareRadioState == dot11_radio_state_on &&
                   p->dot11HardwareRadioState == dot11_radio_state_on) {
            any_on = 1;
        }
    }
    ops->free_memory(data);
    if (any_on) {
        return 1;
    }
    if (any_off) {
        return 0;
    }
    return -1;
}

/* One adapter-selection rule shared by iface/current/scan/join. The chosen
 * GUID is remembered and kept while that adapter is still present and usable,
 * but a connected adapter always wins. */
static SRWLOCK g_iface_lock = SRWLOCK_INIT;
static int g_iface_selected_valid = 0;
static GUID g_iface_selected = {0};

static void clear_selected_iface(void) {
    AcquireSRWLockExclusive(&g_iface_lock);
    g_iface_selected_valid = 0;
    memset(&g_iface_selected, 0, sizeof(g_iface_selected));
    ReleaseSRWLockExclusive(&g_iface_lock);
}

static void remember_selected_iface(const GUID *guid) {
    AcquireSRWLockExclusive(&g_iface_lock);
    g_iface_selected = *guid;
    g_iface_selected_valid = 1;
    ReleaseSRWLockExclusive(&g_iface_lock);
}

/*
 * Select from an enumerated interface list.
 * Returns 0 ok (chosen is usable), -1 no interface, -2 every radio is off
 * (chosen still holds one interface). Prefers a connected adapter, then the
 * previously selected adapter while it remains usable.
 */
static int select_from_list(const WfWlanOps *ops, HANDLE handle,
                            WLAN_INTERFACE_INFO_LIST *list, IfaceInfo *out,
                            int *radio_out) {
    if (list == NULL || list->dwNumberOfItems == 0) {
        return -1;
    }
    GUID cached;
    int have_cached = 0;
    AcquireSRWLockShared(&g_iface_lock);
    if (g_iface_selected_valid) {
        cached = g_iface_selected;
        have_cached = 1;
    }
    ReleaseSRWLockShared(&g_iface_lock);

    int have_non_off = 0, have_off = 0;
    int best_non_off_score = -1, best_off_score = -1;
    DWORD best_non_off_idx = 0, best_off_idx = 0;
    int best_radio = 1;
    for (DWORD i = 0; i < list->dwNumberOfItems; ++i) {
        const WLAN_INTERFACE_INFO *ii = &list->InterfaceInfo[i];
        int radio = query_radio_state(ops, handle, &ii->InterfaceGuid);
        int score = state_rank(ii->isState);
        if (radio != 0) {
            if (radio == 1) {
                score += 20;
            } else {
                score += 10;
            }
            if (have_cached && IsEqualGUID(&ii->InterfaceGuid, &cached) &&
                ii->isState != wlan_interface_state_not_ready) {
                score += 50;
            }
            if (!have_non_off || score > best_non_off_score) {
                have_non_off = 1;
                best_non_off_score = score;
                best_non_off_idx = i;
                best_radio = radio;
            }
        } else {
            if (!have_off || score > best_off_score) {
                have_off = 1;
                best_off_score = score;
                best_off_idx = i;
            }
        }
    }
    if (have_non_off) {
        copy_iface_info(out, &list->InterfaceInfo[best_non_off_idx]);
        if (radio_out != NULL) {
            *radio_out = best_radio;
        }
        AcquireSRWLockExclusive(&g_iface_lock);
        g_iface_selected = out->guid;
        g_iface_selected_valid = 1;
        ReleaseSRWLockExclusive(&g_iface_lock);
        return 0;
    }
    if (have_off) {
        copy_iface_info(out, &list->InterfaceInfo[best_off_idx]);
        if (radio_out != NULL) {
            *radio_out = 0;
        }
        return -2;
    }
    return -1;
}

/* ------------------------------------------------------------------------- */
/* wf_wifi_power, wf_wifi_iface, wf_wifi_current                              */
/* ------------------------------------------------------------------------- */

int32_t wf_wifi_power(void) {
    const WfWlanOps *ops = current_ops();
    HANDLE handle = NULL;
    DWORD negotiated = 0;
    if (ops->open_handle(2u, NULL, &negotiated, &handle) != ERROR_SUCCESS || handle == NULL) {
        if (handle != NULL) {
            ops->close_handle(handle, NULL);
        }
        return -1;
    }
    WLAN_INTERFACE_INFO_LIST *list = NULL;
    DWORD r = ops->enum_interfaces(handle, NULL, &list);
    if (r != ERROR_SUCCESS || list == NULL || list->dwNumberOfItems == 0) {
        if (list != NULL) {
            ops->free_memory(list);
        }
        ops->close_handle(handle, NULL);
        return -1;
    }
    int any_on = 0, any_off = 0;
    for (DWORD i = 0; i < list->dwNumberOfItems; ++i) {
        int radio = query_radio_state(ops, handle, &list->InterfaceInfo[i].InterfaceGuid);
        if (radio == 1) {
            any_on = 1;
        } else if (radio == 0) {
            any_off = 1;
        }
    }
    ops->free_memory(list);
    ops->close_handle(handle, NULL);
    if (any_on) {
        return 1;
    }
    if (any_off) {
        return 0;
    }
    return -1;
}

int32_t wf_wifi_iface(uint8_t *out, uint64_t cap) {
    const WfWlanOps *ops = current_ops();
    HANDLE handle = NULL;
    DWORD negotiated = 0;
    if (ops->open_handle(2u, NULL, &negotiated, &handle) != ERROR_SUCCESS || handle == NULL) {
        if (handle != NULL) {
            ops->close_handle(handle, NULL);
        }
        return -1;
    }
    WLAN_INTERFACE_INFO_LIST *list = NULL;
    DWORD r = ops->enum_interfaces(handle, NULL, &list);
    if (r != ERROR_SUCCESS || list == NULL || list->dwNumberOfItems == 0) {
        if (list != NULL) {
            ops->free_memory(list);
        }
        ops->close_handle(handle, NULL);
        return -1;
    }
    IfaceInfo chosen;
    memset(&chosen, 0, sizeof(chosen));
    int radio = -1;
    int sel = select_from_list(ops, handle, list, &chosen, &radio);
    ops->free_memory(list);
    if (sel == -1) {
        ops->close_handle(handle, NULL);
        return -1;
    }
    const WCHAR *desc = chosen.description;
    size_t wlen = 0;
    while (wlen < 256u && desc[wlen] != L'\0') {
        ++wlen;
    }
    if (wlen == 0) {
        ops->close_handle(handle, NULL);
        return -1;
    }
    int needed = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, desc, (int)wlen,
                                     NULL, 0, NULL, NULL);
    if (needed <= 0) {
        ops->close_handle(handle, NULL);
        return -1;
    }
    if ((uint64_t)needed > cap || out == NULL) {
        ops->close_handle(handle, NULL);
        return -2;
    }
    int written = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, desc, (int)wlen,
                                      (char *)out, needed, NULL, NULL);
    ops->close_handle(handle, NULL);
    if (written != needed) {
        return -1;
    }
    return (int32_t)written;
}

typedef struct {
    int connected;
    int access_denied;
    int no_interface;
    WLAN_CONNECTION_ATTRIBUTES attrs;
} CurrentQuery;

static void query_current_connection(const WfWlanOps *ops, HANDLE handle,
                                     const GUID *guid, CurrentQuery *out) {
    memset(out, 0, sizeof(*out));
    DWORD size = 0;
    PVOID data = NULL;
    WLAN_OPCODE_VALUE_TYPE vt = wlan_opcode_value_type_invalid;
    DWORD r = ops->query_interface(handle, guid, wlan_intf_opcode_current_connection, NULL,
                                   &size, &data, &vt);
    if (r == ERROR_ACCESS_DENIED) {
        out->access_denied = 1;
        if (data != NULL) {
            ops->free_memory(data);
        }
        return;
    }
    if (r != ERROR_SUCCESS || data == NULL) {
        if (data != NULL) {
            ops->free_memory(data);
        }
        if (is_no_service_error(r)) {
            out->no_interface = 1;
        }
        return;
    }
    if (size >= sizeof(WLAN_CONNECTION_ATTRIBUTES)) {
        memcpy(&out->attrs, data, sizeof(out->attrs));
        out->connected = out->attrs.isState == wlan_interface_state_connected;
    }
    ops->free_memory(data);
}

int32_t wf_wifi_current(uint8_t *ssid, uint64_t ssid_cap, uint64_t *ssid_len,
                        uint8_t *bssid, uint64_t bssid_cap, uint64_t *bssid_len,
                        int32_t *rssi, int32_t *phy, int32_t *security,
                        int32_t with_details) {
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
    const WfWlanOps *ops = current_ops();
    HANDLE handle = NULL;
    DWORD negotiated = 0;
    if (ops->open_handle(2u, NULL, &negotiated, &handle) != ERROR_SUCCESS || handle == NULL) {
        if (handle != NULL) {
            ops->close_handle(handle, NULL);
        }
        return -1;
    }
    WLAN_INTERFACE_INFO_LIST *list = NULL;
    DWORD r = ops->enum_interfaces(handle, NULL, &list);
    if (r != ERROR_SUCCESS || list == NULL || list->dwNumberOfItems == 0) {
        if (list != NULL) {
            ops->free_memory(list);
        }
        ops->close_handle(handle, NULL);
        return -1;
    }
    IfaceInfo chosen;
    memset(&chosen, 0, sizeof(chosen));
    int radio = -1;
    int sel = select_from_list(ops, handle, list, &chosen, &radio);
    ops->free_memory(list);
    if (sel == -1) {
        ops->close_handle(handle, NULL);
        return -1;
    }
    if (sel == -2) {
        ops->close_handle(handle, NULL);
        return 0;
    }
    if (chosen.state != wlan_interface_state_connected) {
        ops->close_handle(handle, NULL);
        return 0;
    }
    CurrentQuery cq;
    query_current_connection(ops, handle, &chosen.guid, &cq);
    if (cq.access_denied) {
        location_mark_denied();
        ops->close_handle(handle, NULL);
        return 0;
    }
    if (cq.no_interface) {
        ops->close_handle(handle, NULL);
        return -1;
    }
    if (!cq.connected) {
        ops->close_handle(handle, NULL);
        return 0;
    }
    const DOT11_SSID *dot11 = &cq.attrs.wlanAssociationAttributes.dot11Ssid;
    uint32_t len = dot11->uSSIDLength;
    int32_t result = 0;
    if (len == 0) {
        result = 0;
    } else if (len > 32u || len >= WF_SSID_CAP) {
        result = -2;
    } else if (len == 10 && memcmp(dot11->ucSSID, "<redacted>", 10) == 0) {
        result = 0;
    } else if (!is_utf8(dot11->ucSSID, len)) {
        result = -2;
    } else if ((uint64_t)len > ssid_cap || ssid == NULL) {
        result = -2;
    } else {
        memcpy(ssid, dot11->ucSSID, len);
        if (ssid_len != NULL) {
            *ssid_len = (uint64_t)len;
        }
        /* Live RSSI in dBm from WlanQueryInterface(wlan_intf_opcode_rssi). */
        int32_t live = 0;
        DWORD rsize = 0;
        PVOID rdata = NULL;
        DWORD rr = ops->query_interface(handle, &chosen.guid, wlan_intf_opcode_rssi, NULL,
                                        &rsize, &rdata, NULL);
        if (rr == ERROR_SUCCESS && rdata != NULL && rsize >= sizeof(LONG)) {
            live = (int32_t)(*(const LONG *)rdata);
        }
        if (rdata != NULL) {
            ops->free_memory(rdata);
        }
        if (live == 0) {
            ULONG quality = cq.attrs.wlanAssociationAttributes.wlanSignalQuality;
            if (quality > 100u) {
                quality = 100u;
            }
            live = -100 + (int32_t)(quality / 2u);
        }
        if (rssi != NULL) {
            *rssi = live;
        }
        if (with_details != 0) {
            if (bssid != NULL && bssid_len != NULL && bssid_cap >= 17u) {
                uint8_t text[17];
                uint32_t n = format_bssid(cq.attrs.wlanAssociationAttributes.dot11Bssid, text);
                if ((uint64_t)n <= bssid_cap) {
                    memcpy(bssid, text, n);
                    *bssid_len = n;
                }
            }
            if (phy != NULL) {
                *phy = map_phy(cq.attrs.wlanAssociationAttributes.dot11PhyType);
            }
            if (security != NULL) {
                *security = security_from_attributes(&cq.attrs.wlanSecurityAttributes);
            }
        }
        result = 1;
        location_note_allowed();
    }
    ops->close_handle(handle, NULL);
    return result;
}

/* ------------------------------------------------------------------------- */
/* Notification context shared by scan and join workers                       */
/* ------------------------------------------------------------------------- */

typedef struct {
    SRWLOCK lock;
    CONDITION_VARIABLE cv;
    GUID iface;
    int have_iface;
    int scan_complete;
    int scan_fail;
    int removed;
    int connect_failed;
    int connect_event;
    int32_t fail_reason;
    int have_target;
    int target_started;
    uint8_t target_ssid[32];
    uint32_t target_ssid_len;
    wchar_t target_profile[256];
} NotifyCtx;

static void notify_init(NotifyCtx *ctx, const GUID *iface) {
    memset(ctx, 0, sizeof(*ctx));
    InitializeSRWLock(&ctx->lock);
    InitializeConditionVariable(&ctx->cv);
    ctx->iface = *iface;
    ctx->have_iface = 1;
}

static int profile_array_equals(const WCHAR *profile, size_t cap, const wchar_t *target) {
    for (size_t i = 0; i < cap; ++i) {
        if (profile[i] != target[i]) {
            return 0;
        }
        if (profile[i] == L'\0') {
            return 1;
        }
    }
    return 0;
}

/* Connection notifications are global to the interface. When the event
 * carries an SSID, only that SSID decides whether it belongs to the target
 * (a profile can hold several SSIDs). The profile name is used only when the
 * event has no SSID; an event with neither SSID nor profile is ignored. */
static int connection_notification_matches(const NotifyCtx *ctx,
                                           const WLAN_CONNECTION_NOTIFICATION_DATA *cn) {
    if (!ctx->have_target) {
        return 0;
    }
    uint32_t len = cn->dot11Ssid.uSSIDLength;
    if (len > 0) {
        return len == ctx->target_ssid_len && len <= 32u &&
               memcmp(cn->dot11Ssid.ucSSID, ctx->target_ssid, len) == 0;
    }
    if (ctx->target_profile[0] != L'\0' &&
        profile_array_equals(cn->strProfileName, WLAN_MAX_NAME_LENGTH, ctx->target_profile)) {
        return 1;
    }
    return 0;
}

static VOID CALLBACK wlan_notify_cb(PWLAN_NOTIFICATION_DATA data, PVOID context) {
    if (data == NULL || context == NULL) {
        return;
    }
    if (data->NotificationSource != WLAN_NOTIFICATION_SOURCE_ACM) {
        return;
    }
    NotifyCtx *ctx = (NotifyCtx *)context;
    AcquireSRWLockExclusive(&ctx->lock);
    int ours = !ctx->have_iface || IsEqualGUID(&data->InterfaceGuid, &ctx->iface);
    if (ours) {
        int have_cn = data->pData != NULL &&
                      data->dwDataSize >= sizeof(WLAN_CONNECTION_NOTIFICATION_DATA);
        const WLAN_CONNECTION_NOTIFICATION_DATA *cn =
            have_cn ? (const WLAN_CONNECTION_NOTIFICATION_DATA *)data->pData : NULL;
        switch (data->NotificationCode) {
            case wlan_notification_acm_scan_complete:
                ctx->scan_complete = 1;
                break;
            case wlan_notification_acm_scan_fail:
                ctx->scan_fail = 1;
                break;
            case wlan_notification_acm_interface_removal:
                ctx->removed = 1;
                break;
            case wlan_notification_acm_connection_complete:
                if (have_cn && connection_notification_matches(ctx, cn)) {
                    if (cn->wlanReasonCode != 0) {
                        ctx->connect_failed = 1;
                        ctx->fail_reason = (int32_t)cn->wlanReasonCode;
                    } else {
                        ctx->connect_event = 1;
                    }
                }
                break;
            case wlan_notification_acm_connection_attempt_fail:
                if (have_cn && connection_notification_matches(ctx, cn)) {
                    ctx->connect_failed = 1;
                    ctx->fail_reason = (int32_t)cn->wlanReasonCode;
                }
                break;
            case wlan_notification_acm_disconnected:
                /* A disconnect for the old network during WlanConnect (before
                 * the target connection has started) must not fail the join. */
                if (ctx->target_started && have_cn && connection_notification_matches(ctx, cn)) {
                    ctx->connect_failed = 1;
                    ctx->fail_reason = (int32_t)cn->wlanReasonCode;
                }
                break;
            default:
                break;
        }
    }
    WakeAllConditionVariable(&ctx->cv);
    ReleaseSRWLockExclusive(&ctx->lock);
}

static int register_acm_notifications(const WfWlanOps *ops, HANDLE handle, NotifyCtx *ctx) {
    DWORD r = ops->register_notification(handle, WLAN_NOTIFICATION_SOURCE_ACM, TRUE,
                                         wlan_notify_cb, ctx, NULL, NULL);
    return r == ERROR_SUCCESS;
}

static void unregister_notifications(const WfWlanOps *ops, HANDLE handle) {
    ops->register_notification(handle, WLAN_NOTIFICATION_SOURCE_NONE, FALSE, NULL, NULL,
                               NULL, NULL);
}

/* ------------------------------------------------------------------------- */
/* Scan records and scanning with an existing handle                          */
/* ------------------------------------------------------------------------- */

typedef struct {
    uint8_t ssid[WF_SSID_CAP];
    uint32_t ssid_len;
    uint8_t bssid[WF_BSSID_CAP];
    uint32_t bssid_len;
    int32_t rssi;
    int32_t phy;
    int32_t security;
} ScanRecord;

typedef enum {
    SCAN_OK = 0,
    SCAN_ERR_NO_INTERFACE,
    SCAN_ERR_POWER_OFF,
    SCAN_ERR_FAILED,
    SCAN_ERR_NO_MEMORY,
    SCAN_ERR_DENIED,
    SCAN_ERR_REMOVED
} ScanOutcome;

static ScanOutcome scan_handle(const WfWlanOps *ops, HANDLE handle, const GUID *guid,
                               NotifyCtx *ctx, uint32_t timeout_ms, ScanRecord **out_records,
                               int32_t *out_count) {
    *out_records = NULL;
    *out_count = 0;
    AcquireSRWLockExclusive(&ctx->lock);
    ctx->scan_complete = 0;
    ctx->scan_fail = 0;
    int already_removed = ctx->removed;
    ReleaseSRWLockExclusive(&ctx->lock);
    if (already_removed) {
        return SCAN_ERR_REMOVED;
    }
    DWORD r = ops->scan(handle, guid, NULL, NULL, NULL);
    if (r != ERROR_SUCCESS) {
        if (r == ERROR_ACCESS_DENIED) {
            location_mark_denied();
            return SCAN_ERR_DENIED;
        }
        if (r == ERROR_NDIS_DOT11_POWER_STATE_INVALID) {
            return SCAN_ERR_POWER_OFF;
        }
        if (r == ERROR_NOT_ENOUGH_MEMORY) {
            return SCAN_ERR_NO_MEMORY;
        }
        if (is_no_service_error(r)) {
            return SCAN_ERR_NO_INTERFACE;
        }
        return SCAN_ERR_FAILED;
    }
    ULONGLONG deadline = GetTickCount64() + (ULONGLONG)timeout_ms;
    int complete = 0, failed = 0, removed = 0;
    AcquireSRWLockExclusive(&ctx->lock);
    for (;;) {
        if (ctx->scan_complete || ctx->scan_fail || ctx->removed) {
            break;
        }
        ULONGLONG now = GetTickCount64();
        if (now >= deadline) {
            break;
        }
        ULONGLONG left = deadline - now;
        DWORD ms = left > 0xFFFFFFFFu ? 0xFFFFFFFFu : (DWORD)left;
        SleepConditionVariableSRW(&ctx->cv, &ctx->lock, ms, 0);
    }
    complete = ctx->scan_complete;
    failed = ctx->scan_fail;
    removed = ctx->removed;
    ReleaseSRWLockExclusive(&ctx->lock);
    (void)complete;
    if (removed) {
        return SCAN_ERR_REMOVED;
    }
    if (failed) {
        return SCAN_ERR_FAILED;
    }
    WLAN_BSS_LIST *bss_list = NULL;
    r = ops->get_network_bss_list(handle, guid, NULL, dot11_BSS_type_any, FALSE, NULL,
                                  &bss_list);
    if (r != ERROR_SUCCESS) {
        if (bss_list != NULL) {
            ops->free_memory(bss_list);
        }
        if (r == ERROR_ACCESS_DENIED) {
            location_mark_denied();
            return SCAN_ERR_DENIED;
        }
        if (r == ERROR_NDIS_DOT11_POWER_STATE_INVALID) {
            return SCAN_ERR_POWER_OFF;
        }
        if (r == ERROR_NOT_ENOUGH_MEMORY) {
            return SCAN_ERR_NO_MEMORY;
        }
        if (is_no_service_error(r)) {
            return SCAN_ERR_NO_INTERFACE;
        }
        return SCAN_ERR_FAILED;
    }
    if (bss_list == NULL) {
        return SCAN_OK;
    }
    DWORD items = bss_list->dwNumberOfItems;
    if (items == 0) {
        ops->free_memory(bss_list);
        return SCAN_OK;
    }
    if ((size_t)items > SIZE_MAX / sizeof(ScanRecord)) {
        ops->free_memory(bss_list);
        return SCAN_ERR_NO_MEMORY;
    }
    ScanRecord *records = (ScanRecord *)calloc((size_t)items, sizeof(ScanRecord));
    if (records == NULL) {
        ops->free_memory(bss_list);
        return SCAN_ERR_NO_MEMORY;
    }
    int32_t count = 0;
    const WLAN_BSS_ENTRY *entries = &bss_list->wlanBssEntries[0];
    for (DWORD i = 0; i < items; ++i) {
        const WLAN_BSS_ENTRY *e = &entries[i];
        uint32_t len = e->dot11Ssid.uSSIDLength;
        if (len == 0 || len > 32u || len >= WF_SSID_CAP) {
            continue;
        }
        if (!ssid_usable(e->dot11Ssid.ucSSID, len)) {
            continue;
        }
        ScanRecord *rec = &records[count];
        memcpy(rec->ssid, e->dot11Ssid.ucSSID, len);
        rec->ssid_len = len;
        rec->bssid_len = format_bssid(e->dot11Bssid, rec->bssid);
        rec->rssi = (int32_t)e->lRssi;
        rec->phy = map_phy(e->dot11BssPhyType);
        rec->security = security_from_bss(e);
        ++count;
    }
    ops->free_memory(bss_list);
    if (count == 0) {
        free(records);
        return SCAN_OK;
    }
    *out_records = records;
    *out_count = count;
    return SCAN_OK;
}

/* ------------------------------------------------------------------------- */
/* Async scan job                                                             */
/* ------------------------------------------------------------------------- */

typedef struct {
    volatile LONG state;
    int32_t count;
    ScanRecord *records;
    HANDLE thread;
} ScanJob;

static void scan_finish(ScanJob *job, int32_t state, ScanRecord *records, int32_t count) {
    job->records = records;
    job->count = count;
    InterlockedExchange(&job->state, (LONG)state);
}

static DWORD WINAPI scan_worker(LPVOID param) {
    ScanJob *job = (ScanJob *)param;
    const WfWlanOps *ops = current_ops();
    AcquireSRWLockShared(&g_config_lock);
    uint32_t timeout_ms = g_scan_timeout_ms;
    ReleaseSRWLockShared(&g_config_lock);
    HANDLE handle = NULL;
    DWORD negotiated = 0;
    DWORD r = ops->open_handle(2u, NULL, &negotiated, &handle);
    if (r != ERROR_SUCCESS || handle == NULL) {
        if (handle != NULL) {
            ops->close_handle(handle, NULL);
        }
        scan_finish(job, r == ERROR_NOT_ENOUGH_MEMORY ? WF_SCAN_ERR_NO_MEMORY
                                                      : WF_SCAN_ERR_NO_INTERFACE,
                    NULL, 0);
        return 0;
    }
    WLAN_INTERFACE_INFO_LIST *list = NULL;
    r = ops->enum_interfaces(handle, NULL, &list);
    if (r != ERROR_SUCCESS || list == NULL || list->dwNumberOfItems == 0) {
        if (list != NULL) {
            ops->free_memory(list);
        }
        ops->close_handle(handle, NULL);
        scan_finish(job, r == ERROR_NOT_ENOUGH_MEMORY ? WF_SCAN_ERR_NO_MEMORY
                                                      : WF_SCAN_ERR_NO_INTERFACE,
                    NULL, 0);
        return 0;
    }
    IfaceInfo chosen;
    int radio = -1;
    int sel = select_from_list(ops, handle, list, &chosen, &radio);
    ops->free_memory(list);
    if (sel == -1) {
        ops->close_handle(handle, NULL);
        scan_finish(job, WF_SCAN_ERR_NO_INTERFACE, NULL, 0);
        return 0;
    }
    if (sel == -2) {
        ops->close_handle(handle, NULL);
        scan_finish(job, WF_SCAN_ERR_POWER_OFF, NULL, 0);
        return 0;
    }
    if (sel == -3) {
        ops->close_handle(handle, NULL);
        scan_finish(job, WF_SCAN_ERR_NO_MEMORY, NULL, 0);
        return 0;
    }
    (void)radio;
    NotifyCtx ctx;
    notify_init(&ctx, &chosen.guid);
    if (!register_acm_notifications(ops, handle, &ctx)) {
        ops->close_handle(handle, NULL);
        scan_finish(job, WF_SCAN_ERR_SCAN_FAILED, NULL, 0);
        return 0;
    }
    ScanRecord *records = NULL;
    int32_t count = 0;
    ScanOutcome outcome = scan_handle(ops, handle, &chosen.guid, &ctx, timeout_ms,
                                      &records, &count);
    unregister_notifications(ops, handle);
    ops->close_handle(handle, NULL);
    int32_t state = WF_SCAN_ERR_SCAN_FAILED;
    switch (outcome) {
        case SCAN_OK:
            location_note_allowed();
            state = WF_SCAN_DONE;
            break;
        case SCAN_ERR_NO_INTERFACE:
        case SCAN_ERR_REMOVED:
            state = WF_SCAN_ERR_NO_INTERFACE;
            break;
        case SCAN_ERR_POWER_OFF:
            state = WF_SCAN_ERR_POWER_OFF;
            break;
        case SCAN_ERR_NO_MEMORY:
            state = WF_SCAN_ERR_NO_MEMORY;
            break;
        case SCAN_ERR_DENIED:
            state = WF_SCAN_ERR_SCAN_FAILED;
            break;
        case SCAN_ERR_FAILED:
        default:
            state = WF_SCAN_ERR_SCAN_FAILED;
            break;
    }
    if (outcome != SCAN_OK) {
        free(records);
        records = NULL;
        count = 0;
    }
    scan_finish(job, state, records, count);
    return 0;
}

uint64_t wf_scan_start(void) {
    ScanJob *job = (ScanJob *)calloc(1, sizeof(ScanJob));
    if (job == NULL) {
        return 0;
    }
    job->state = WF_SCAN_PENDING;
    HANDLE thread = CreateThread(NULL, 0, scan_worker, job, 0, NULL);
    if (thread == NULL) {
        free(job);
        return 0;
    }
    job->thread = thread;
    return (uint64_t)(uintptr_t)job;
}

int32_t wf_scan_poll(uint64_t handle) {
    if (handle == 0) {
        return WF_SCAN_ERR_INVALID_HANDLE;
    }
    ScanJob *job = (ScanJob *)(uintptr_t)handle;
    LONG state = InterlockedCompareExchange(&job->state, 0, 0);
    return (int32_t)state;
}

int32_t wf_scan_count(uint64_t handle) {
    if (handle == 0) {
        return 0;
    }
    ScanJob *job = (ScanJob *)(uintptr_t)handle;
    LONG state = InterlockedCompareExchange(&job->state, 0, 0);
    if (state != WF_SCAN_DONE) {
        return 0;
    }
    return job->count;
}

int32_t wf_scan_at(uint64_t handle, int32_t idx,
                   uint8_t *ssid, uint64_t ssid_cap, uint64_t *ssid_len,
                   uint8_t *bssid, uint64_t bssid_cap, uint64_t *bssid_len,
                   int32_t *rssi, int32_t *phy, int32_t *security) {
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
    if (handle == 0) {
        return -1;
    }
    ScanJob *job = (ScanJob *)(uintptr_t)handle;
    LONG state = InterlockedCompareExchange(&job->state, 0, 0);
    if (state != WF_SCAN_DONE || idx < 0 || idx >= job->count || job->records == NULL) {
        return -1;
    }
    const ScanRecord *rec = &job->records[idx];
    if ((uint64_t)rec->ssid_len > ssid_cap || ssid == NULL) {
        return -2;
    }
    memcpy(ssid, rec->ssid, rec->ssid_len);
    if (ssid_len != NULL) {
        *ssid_len = rec->ssid_len;
    }
    if (bssid != NULL && bssid_len != NULL && rec->bssid_len > 0 &&
        (uint64_t)rec->bssid_len <= bssid_cap) {
        memcpy(bssid, rec->bssid, rec->bssid_len);
        *bssid_len = rec->bssid_len;
    }
    if (rssi != NULL) {
        *rssi = rec->rssi;
    }
    if (phy != NULL) {
        *phy = rec->phy;
    }
    if (security != NULL) {
        *security = rec->security;
    }
    return 0;
}

void wf_scan_release(uint64_t handle) {
    if (handle == 0) {
        return;
    }
    ScanJob *job = (ScanJob *)(uintptr_t)handle;
    if (job->thread != NULL) {
        WaitForSingleObject(job->thread, INFINITE);
        CloseHandle(job->thread);
    }
    free(job->records);
    free(job);
}

/* ------------------------------------------------------------------------- */
/* Profiles: saved networks and SSID matching                                 */
/* ------------------------------------------------------------------------- */

typedef struct {
    uint32_t len;
    uint8_t data[WF_SSID_CAP];
} SavedName;

static SRWLOCK g_pref_lock = SRWLOCK_INIT;
static SavedName *g_pref_names = NULL;
static size_t g_pref_count = 0;
static int g_pref_valid = 0;

static void clear_preferred_locked(void) {
    free(g_pref_names);
    g_pref_names = NULL;
    g_pref_count = 0;
    g_pref_valid = 0;
}

static int add_saved_name(SavedName **names, size_t *count, size_t *cap,
                          const uint8_t *ssid, size_t len) {
    for (size_t i = 0; i < *count; ++i) {
        if ((*names)[i].len == len && memcmp((*names)[i].data, ssid, len) == 0) {
            return 1;
        }
    }
    if (*count == *cap) {
        size_t next = *cap == 0 ? 8u : *cap * 2u;
        if (next < *cap || next > SIZE_MAX / sizeof(SavedName)) {
            return 0;
        }
        SavedName *grown = (SavedName *)realloc(*names, next * sizeof(SavedName));
        if (grown == NULL) {
            return 0;
        }
        *names = grown;
        *cap = next;
    }
    SavedName *slot = &(*names)[(*count)++];
    memset(slot, 0, sizeof(*slot));
    slot->len = (uint32_t)len;
    memcpy(slot->data, ssid, len);
    return 1;
}

typedef int (*ProfileVisitor)(void *ctx, const uint8_t *ssid, uint32_t len,
                              const wchar_t *profile_name, DOT11_BSS_TYPE bss_type);

typedef struct {
    ProfileVisitor visitor;
    void *ctx;
    const wchar_t *profile_name;
    DOT11_BSS_TYPE bss_type;
    int stop;
} VisitDispatch;

static int visit_ssid_dispatch(void *vctx, const uint8_t *ssid, size_t len) {
    VisitDispatch *d = (VisitDispatch *)vctx;
    if (d->visitor(d->ctx, ssid, (uint32_t)len, d->profile_name, d->bss_type) != 0) {
        d->stop = 1;
        return 1;
    }
    return 0;
}

static int visit_profiles_on_interface(const WfWlanOps *ops, HANDLE handle, const GUID *guid,
                                       ProfileVisitor visitor, void *visitor_ctx,
                                       int *list_ok_out) {
    if (list_ok_out != NULL) {
        *list_ok_out = 0;
    }
    WLAN_PROFILE_INFO_LIST *list = NULL;
    DWORD r = ops->get_profile_list(handle, guid, NULL, &list);
    if (r != ERROR_SUCCESS || list == NULL) {
        if (list != NULL) {
            ops->free_memory(list);
        }
        return 0;
    }
    if (list_ok_out != NULL) {
        *list_ok_out = 1;
    }
    int stop = 0;
    for (DWORD i = 0; i < list->dwNumberOfItems && !stop; ++i) {
        const WLAN_PROFILE_INFO *pi = &list->ProfileInfo[i];
        size_t plen = 0;
        while (plen < 255u && pi->strProfileName[plen] != L'\0') {
            ++plen;
        }
        if (plen == 0) {
            continue;
        }
        wchar_t profile_name[256];
        memcpy(profile_name, pi->strProfileName, plen * sizeof(wchar_t));
        profile_name[plen] = L'\0';
        LPWSTR xml = NULL;
        DWORD flags = 0; /* No WLAN_PROFILE_GET_PLAINTEXT_KEY: never read keys. */
        DWORD access = 0;
        r = ops->get_profile(handle, guid, profile_name, NULL, &xml, &flags, &access);
        if (r != ERROR_SUCCESS || xml == NULL) {
            if (xml != NULL) {
                ops->free_memory(xml);
            }
            continue;
        }
        const wchar_t *xml_end = xml + wcslen(xml);
        VisitDispatch dispatch;
        dispatch.visitor = visitor;
        dispatch.ctx = visitor_ctx;
        dispatch.profile_name = profile_name;
        dispatch.bss_type = parse_profile_connection_type(xml, xml_end);
        dispatch.stop = 0;
        parse_profile_ssids(xml, xml_end, visit_ssid_dispatch, &dispatch);
        if (dispatch.stop) {
            stop = 1;
        }
        ops->free_memory(xml);
    }
    ops->free_memory(list);
    return 0;
}

typedef struct {
    SavedName **names;
    size_t *count;
    size_t *cap;
    int oom;
} PreferredCollect;

static int preferred_visitor(void *vctx, const uint8_t *ssid, uint32_t len,
                             const wchar_t *profile_name, DOT11_BSS_TYPE bss_type) {
    (void)profile_name;
    (void)bss_type;
    PreferredCollect *c = (PreferredCollect *)vctx;
    if (!add_saved_name(c->names, c->count, c->cap, ssid, len)) {
        c->oom = 1;
        return 1;
    }
    return 0;
}

int32_t wf_preferred_refresh(void) {
    const WfWlanOps *ops = current_ops();
    HANDLE handle = NULL;
    DWORD negotiated = 0;
    DWORD r = ops->open_handle(2u, NULL, &negotiated, &handle);
    if (r != ERROR_SUCCESS || handle == NULL) {
        if (handle != NULL) {
            ops->close_handle(handle, NULL);
        }
        AcquireSRWLockExclusive(&g_pref_lock);
        clear_preferred_locked();
        ReleaseSRWLockExclusive(&g_pref_lock);
        return -1;
    }
    WLAN_INTERFACE_INFO_LIST *list = NULL;
    r = ops->enum_interfaces(handle, NULL, &list);
    if (r != ERROR_SUCCESS || list == NULL || list->dwNumberOfItems == 0) {
        if (list != NULL) {
            ops->free_memory(list);
        }
        ops->close_handle(handle, NULL);
        AcquireSRWLockExclusive(&g_pref_lock);
        clear_preferred_locked();
        ReleaseSRWLockExclusive(&g_pref_lock);
        return -1;
    }
    SavedName *names = NULL;
    size_t count = 0, cap = 0;
    int any_list_ok = 0;
    int failed = 0;
    for (DWORD i = 0; i < list->dwNumberOfItems; ++i) {
        int list_ok = 0;
        PreferredCollect collect = {&names, &count, &cap, 0};
        visit_profiles_on_interface(ops, handle, &list->InterfaceInfo[i].InterfaceGuid,
                                    preferred_visitor, &collect, &list_ok);
        if (list_ok) {
            any_list_ok = 1;
        }
        if (collect.oom) {
            failed = 1;
            break;
        }
    }
    ops->free_memory(list);
    ops->close_handle(handle, NULL);
    if (failed || !any_list_ok) {
        free(names);
        AcquireSRWLockExclusive(&g_pref_lock);
        clear_preferred_locked();
        ReleaseSRWLockExclusive(&g_pref_lock);
        return -1;
    }
    AcquireSRWLockExclusive(&g_pref_lock);
    free(g_pref_names);
    g_pref_names = names;
    g_pref_count = count;
    g_pref_valid = 1;
    ReleaseSRWLockExclusive(&g_pref_lock);
    return (int32_t)count;
}

int32_t wf_preferred_count(void) {
    AcquireSRWLockShared(&g_pref_lock);
    int32_t count = (g_pref_valid && g_pref_count <= (size_t)INT32_MAX)
                        ? (int32_t)g_pref_count
                        : 0;
    ReleaseSRWLockShared(&g_pref_lock);
    return count;
}

int32_t wf_preferred_at(int32_t idx, uint8_t *out, uint64_t cap, uint64_t *out_len) {
    if (out_len != NULL) {
        *out_len = 0;
    }
    AcquireSRWLockShared(&g_pref_lock);
    if (!g_pref_valid || idx < 0 || (size_t)idx >= g_pref_count) {
        ReleaseSRWLockShared(&g_pref_lock);
        return -1;
    }
    const SavedName *name = &g_pref_names[idx];
    uint64_t len = name->len;
    if (out_len != NULL) {
        *out_len = len;
    }
    if (out == NULL || len > cap) {
        ReleaseSRWLockShared(&g_pref_lock);
        return -1;
    }
    if (len > 0) {
        memcpy(out, name->data, (size_t)len);
    }
    ReleaseSRWLockShared(&g_pref_lock);
    return 0;
}

static int wildcard_same_ssid(const uint8_t *a, uint32_t alen, const uint8_t *b, uint32_t blen) {
    return alen == blen && memcmp(a, b, alen) == 0;
}

typedef struct {
    const uint8_t *target;
    uint32_t target_len;
    int found;
    wchar_t profile[256];
    DOT11_BSS_TYPE bss_type;
} FindProfile;

static int find_profile_visitor(void *vctx, const uint8_t *ssid, uint32_t len,
                                const wchar_t *profile_name, DOT11_BSS_TYPE bss_type) {
    FindProfile *f = (FindProfile *)vctx;
    if (!wildcard_same_ssid(ssid, len, f->target, f->target_len)) {
        return 0;
    }
    size_t n = 0;
    while (n < 255u && profile_name[n] != L'\0') {
        ++n;
    }
    memcpy(f->profile, profile_name, n * sizeof(wchar_t));
    f->profile[n] = L'\0';
    f->bss_type = bss_type;
    f->found = 1;
    return 1;
}

static int find_profile_for_ssid(const WfWlanOps *ops, HANDLE handle, const GUID *guid,
                                 const uint8_t *target, uint32_t target_len,
                                 FindProfile *out) {
    memset(out, 0, sizeof(*out));
    out->target = target;
    out->target_len = target_len;
    out->bss_type = dot11_BSS_type_infrastructure;
    visit_profiles_on_interface(ops, handle, guid, find_profile_visitor, out, NULL);
    return out->found;
}

/* ------------------------------------------------------------------------- */
/* Async join job                                                             */
/* ------------------------------------------------------------------------- */

typedef struct {
    volatile LONG state;
    int32_t detail;
    uint32_t ssid_len;
    uint8_t ssid[WF_SSID_CAP];
    HANDLE thread;
} JoinJob;

static void join_finish(JoinJob *job, int32_t state, int32_t detail) {
    job->detail = detail;
    InterlockedExchange(&job->state, (LONG)state);
}

/* 1 connected to target, 0 not connected/other network, -1 access denied, -2 gone. */
static int query_connected_target(const WfWlanOps *ops, HANDLE handle, const GUID *guid,
                                  const uint8_t *target, uint32_t target_len) {
    DWORD size = 0;
    PVOID data = NULL;
    DWORD r = ops->query_interface(handle, guid, wlan_intf_opcode_current_connection, NULL,
                                   &size, &data, NULL);
    if (r == ERROR_ACCESS_DENIED) {
        if (data != NULL) {
            ops->free_memory(data);
        }
        return -1;
    }
    if (r != ERROR_SUCCESS || data == NULL) {
        if (data != NULL) {
            ops->free_memory(data);
        }
        if (is_no_service_error(r)) {
            return -2;
        }
        return 0;
    }
    int result = 0;
    if (size >= sizeof(WLAN_CONNECTION_ATTRIBUTES)) {
        const WLAN_CONNECTION_ATTRIBUTES *attrs =
            (const WLAN_CONNECTION_ATTRIBUTES *)data;
        if (attrs->isState == wlan_interface_state_connected) {
            const DOT11_SSID *dot11 = &attrs->wlanAssociationAttributes.dot11Ssid;
            if (dot11->uSSIDLength == target_len && target_len <= 32u &&
                memcmp(dot11->ucSSID, target, target_len) == 0) {
                result = 1;
            }
        }
    }
    ops->free_memory(data);
    return result;
}

static DWORD WINAPI join_worker(LPVOID param) {
    JoinJob *job = (JoinJob *)param;
    const WfWlanOps *ops = current_ops();
    AcquireSRWLockShared(&g_config_lock);
    uint32_t scan_timeout_ms = g_scan_timeout_ms;
    uint32_t join_timeout_ms = g_join_timeout_ms;
    uint32_t join_poll_ms = g_join_poll_ms;
    ReleaseSRWLockShared(&g_config_lock);

    int32_t final_code = WF_JOIN_ERR_NOT_CONNECTED;
    int32_t final_detail = 0;
    HANDLE handle = NULL;
    int registered = 0;
    NotifyCtx ctx;
    memset(&ctx, 0, sizeof(ctx));

    if (!is_utf8(job->ssid, job->ssid_len) || job->ssid_len == 0 || job->ssid_len > 32u) {
        join_finish(job, WF_JOIN_ERR_NO_INTERFACE, 0);
        return 0;
    }
    DWORD negotiated = 0;
    DWORD r = ops->open_handle(2u, NULL, &negotiated, &handle);
    if (r != ERROR_SUCCESS || handle == NULL) {
        if (handle != NULL) {
            ops->close_handle(handle, NULL);
        }
        join_finish(job, r == ERROR_ACCESS_DENIED ? WF_JOIN_ERR_REJECTED
                                                  : WF_JOIN_ERR_NO_INTERFACE,
                    (int32_t)r);
        return 0;
    }
    WLAN_INTERFACE_INFO_LIST *list = NULL;
    r = ops->enum_interfaces(handle, NULL, &list);
    if (r != ERROR_SUCCESS || list == NULL || list->dwNumberOfItems == 0) {
        if (list != NULL) {
            ops->free_memory(list);
        }
        ops->close_handle(handle, NULL);
        join_finish(job, WF_JOIN_ERR_NO_INTERFACE, (int32_t)r);
        return 0;
    }

    IfaceInfo chosen;
    memset(&chosen, 0, sizeof(chosen));
    int radio = -1;
    int sel = select_from_list(ops, handle, list, &chosen, &radio);
    if (sel == -1) {
        ops->free_memory(list);
        final_code = WF_JOIN_ERR_NO_INTERFACE;
        final_detail = 0;
        goto done;
    }
    if (sel == -2) {
        ops->free_memory(list);
        final_code = WF_JOIN_ERR_POWER_OFF;
        final_detail = 0;
        goto done;
    }

    if (chosen.state == wlan_interface_state_connected) {
        int q = query_connected_target(ops, handle, &chosen.guid, job->ssid, job->ssid_len);
        if (q == 1) {
            ops->free_memory(list);
            final_code = WF_JOIN_OK;
            final_detail = 0;
            goto done;
        }
        if (q == -1) {
            ops->free_memory(list);
            location_mark_denied();
            final_code = WF_JOIN_ERR_REJECTED;
            final_detail = (int32_t)ERROR_ACCESS_DENIED;
            goto done;
        }
        if (q == -2) {
            ops->free_memory(list);
            final_code = WF_JOIN_ERR_NO_INTERFACE;
            final_detail = 0;
            goto done;
        }
    }

    FindProfile fp;
    memset(&fp, 0, sizeof(fp));
    int have_profile =
        find_profile_for_ssid(ops, handle, &chosen.guid, job->ssid, job->ssid_len, &fp);
    if (!have_profile) {
        /* Search the chosen adapter first, then other usable adapters, and
         * join on the adapter that owns the profile. */
        for (DWORD i = 0; i < list->dwNumberOfItems; ++i) {
            const WLAN_INTERFACE_INFO *ii = &list->InterfaceInfo[i];
            if (IsEqualGUID(&ii->InterfaceGuid, &chosen.guid)) {
                continue;
            }
            if (ii->isState == wlan_interface_state_not_ready) {
                continue;
            }
            int alt_radio = query_radio_state(ops, handle, &ii->InterfaceGuid);
            if (alt_radio == 0) {
                continue;
            }
            FindProfile alt;
            memset(&alt, 0, sizeof(alt));
            if (find_profile_for_ssid(ops, handle, &ii->InterfaceGuid, job->ssid,
                                      job->ssid_len, &alt)) {
                copy_iface_info(&chosen, ii);
                fp = alt;
                have_profile = 1;
                remember_selected_iface(&chosen.guid);
                break;
            }
        }
    }
    ops->free_memory(list);
    if (!have_profile) {
        final_code = WF_JOIN_ERR_NOT_CONNECTED;
        final_detail = (int32_t)ERROR_NOT_FOUND;
        goto done;
    }

    notify_init(&ctx, &chosen.guid);
    r = ops->register_notification(handle, WLAN_NOTIFICATION_SOURCE_ACM, TRUE, wlan_notify_cb,
                                   &ctx, NULL, NULL);
    if (r != ERROR_SUCCESS) {
        final_code = WF_JOIN_ERR_NOT_CONNECTED;
        final_detail = (int32_t)r;
        goto done;
    }
    registered = 1;

    ScanRecord *records = NULL;
    int32_t record_count = 0;
    ScanOutcome outcome = scan_handle(ops, handle, &chosen.guid, &ctx, scan_timeout_ms,
                                      &records, &record_count);
    int target_seen = 0;
    for (int32_t i = 0; i < record_count; ++i) {
        if (wildcard_same_ssid(records[i].ssid, records[i].ssid_len, job->ssid,
                               job->ssid_len)) {
            target_seen = 1;
            break;
        }
    }
    free(records);
    if (outcome != SCAN_OK) {
        switch (outcome) {
            case SCAN_ERR_NO_INTERFACE:
            case SCAN_ERR_REMOVED:
                final_code = WF_JOIN_ERR_NO_INTERFACE;
                final_detail = 0;
                break;
            case SCAN_ERR_POWER_OFF:
                final_code = WF_JOIN_ERR_POWER_OFF;
                final_detail = 0;
                break;
            case SCAN_ERR_DENIED:
                final_code = WF_JOIN_ERR_REJECTED;
                final_detail = (int32_t)ERROR_ACCESS_DENIED;
                break;
            case SCAN_ERR_NO_MEMORY:
                final_code = WF_JOIN_ERR_INVALID_HANDLE;
                final_detail = 0;
                break;
            case SCAN_ERR_FAILED:
            default:
                final_code = WF_JOIN_ERR_NOT_CONNECTED;
                final_detail = 0;
                break;
        }
        goto done;
    }
    if (!target_seen) {
        final_code = WF_JOIN_ERR_NOT_IN_SCAN;
        final_detail = 0;
        goto done;
    }

    DOT11_SSID dot11;
    memset(&dot11, 0, sizeof(dot11));
    dot11.uSSIDLength = (ULONG)job->ssid_len;
    memcpy(dot11.ucSSID, job->ssid, job->ssid_len);
    WLAN_CONNECTION_PARAMETERS params;
    memset(&params, 0, sizeof(params));
    params.wlanConnectionMode = wlan_connection_mode_profile;
    params.strProfile = fp.profile;
    params.pDot11Ssid = &dot11;
    params.pDesiredBssidList = NULL;
    params.dot11BssType = fp.bss_type;
    params.dwFlags = 0;

    AcquireSRWLockExclusive(&ctx.lock);
    ctx.have_target = 1;
    ctx.target_ssid_len = job->ssid_len;
    memcpy(ctx.target_ssid, job->ssid, job->ssid_len);
    size_t pn = 0;
    while (pn < 255u && fp.profile[pn] != L'\0') {
        ctx.target_profile[pn] = fp.profile[pn];
        ++pn;
    }
    ctx.target_profile[pn] = L'\0';
    ctx.target_started = 0;
    ctx.connect_failed = 0;
    ctx.connect_event = 0;
    ctx.fail_reason = 0;
    int removed_before = ctx.removed;
    ReleaseSRWLockExclusive(&ctx.lock);
    if (removed_before) {
        final_code = WF_JOIN_ERR_NO_INTERFACE;
        final_detail = 0;
        goto done;
    }

    r = ops->connect(handle, &chosen.guid, &params, NULL);
    if (r != ERROR_SUCCESS) {
        AcquireSRWLockExclusive(&ctx.lock);
        int removed = ctx.removed;
        ReleaseSRWLockExclusive(&ctx.lock);
        if (removed) {
            final_code = WF_JOIN_ERR_NO_INTERFACE;
            final_detail = 0;
        } else if (r == ERROR_NDIS_DOT11_POWER_STATE_INVALID) {
            final_code = WF_JOIN_ERR_POWER_OFF;
            final_detail = (int32_t)r;
        } else {
            final_code = WF_JOIN_ERR_REJECTED;
            final_detail = (int32_t)r;
        }
        goto done;
    }

    AcquireSRWLockExclusive(&ctx.lock);
    ctx.target_started = 1;
    ReleaseSRWLockExclusive(&ctx.lock);

    final_code = WF_JOIN_ERR_ACCEPTED_NO_CONNECT;
    final_detail = 0;
    ULONGLONG deadline = GetTickCount64() + (ULONGLONG)join_timeout_ms;
    for (;;) {
        int radio_now = query_radio_state(ops, handle, &chosen.guid);
        if (radio_now == 0) {
            final_code = WF_JOIN_ERR_POWER_OFF;
            final_detail = (int32_t)ERROR_NDIS_DOT11_POWER_STATE_INVALID;
            break;
        }
        int q = query_connected_target(ops, handle, &chosen.guid, job->ssid, job->ssid_len);
        if (q == 1) {
            final_code = WF_JOIN_OK;
            final_detail = 0;
            break;
        }
        if (q == -1) {
            location_mark_denied();
            final_code = WF_JOIN_ERR_REJECTED;
            final_detail = (int32_t)ERROR_ACCESS_DENIED;
            break;
        }
        if (q == -2) {
            final_code = WF_JOIN_ERR_NO_INTERFACE;
            final_detail = 0;
            break;
        }
        int removed = 0, failed = 0, event = 0;
        int32_t reason = 0;
        AcquireSRWLockExclusive(&ctx.lock);
        removed = ctx.removed;
        failed = ctx.connect_failed;
        event = ctx.connect_event;
        reason = ctx.fail_reason;
        if (event) {
            ctx.connect_event = 0;
        }
        ReleaseSRWLockExclusive(&ctx.lock);
        if (removed) {
            final_code = WF_JOIN_ERR_NO_INTERFACE;
            final_detail = 0;
            break;
        }
        if (failed) {
            final_code = WF_JOIN_ERR_NOT_CONNECTED;
            final_detail = reason;
            break;
        }
        ULONGLONG now = GetTickCount64();
        if (now >= deadline) {
            final_code = WF_JOIN_ERR_ACCEPTED_NO_CONNECT;
            final_detail = 0;
            break;
        }
        ULONGLONG left = deadline - now;
        DWORD wait_ms = join_poll_ms;
        if ((ULONGLONG)wait_ms > left) {
            wait_ms = left > 0xFFFFFFFFu ? 0xFFFFFFFFu : (DWORD)left;
        }
        if (wait_ms == 0) {
            wait_ms = 1;
        }
        AcquireSRWLockExclusive(&ctx.lock);
        if (!ctx.removed && !ctx.connect_failed && !ctx.connect_event) {
            SleepConditionVariableSRW(&ctx.cv, &ctx.lock, wait_ms, 0);
        }
        ReleaseSRWLockExclusive(&ctx.lock);
    }

done:
    if (registered) {
        unregister_notifications(ops, handle);
    }
    if (handle != NULL) {
        ops->close_handle(handle, NULL);
    }
    join_finish(job, final_code, final_detail);
    return 0;
}

uint64_t wf_join_start(const uint8_t *ssid, uint64_t len) {
    if (ssid == NULL || len == 0 || len >= WF_SSID_CAP) {
        return 0;
    }
    JoinJob *job = (JoinJob *)calloc(1, sizeof(JoinJob));
    if (job == NULL) {
        return 0;
    }
    job->state = WF_JOIN_PENDING;
    job->ssid_len = (uint32_t)len;
    memcpy(job->ssid, ssid, (size_t)len);
    HANDLE thread = CreateThread(NULL, 0, join_worker, job, 0, NULL);
    if (thread == NULL) {
        free(job);
        return 0;
    }
    job->thread = thread;
    return (uint64_t)(uintptr_t)job;
}

int32_t wf_join_poll(uint64_t handle) {
    if (handle == 0) {
        return WF_JOIN_ERR_INVALID_HANDLE;
    }
    JoinJob *job = (JoinJob *)(uintptr_t)handle;
    LONG state = InterlockedCompareExchange(&job->state, 0, 0);
    return (int32_t)state;
}

int32_t wf_join_detail(uint64_t handle) {
    if (handle == 0) {
        return 0;
    }
    JoinJob *job = (JoinJob *)(uintptr_t)handle;
    if (InterlockedCompareExchange(&job->state, 0, 0) == WF_JOIN_PENDING) {
        return 0;
    }
    return job->detail;
}

void wf_join_release(uint64_t handle) {
    if (handle == 0) {
        return;
    }
    JoinJob *job = (JoinJob *)(uintptr_t)handle;
    if (job->thread != NULL) {
        WaitForSingleObject(job->thread, INFINITE);
        CloseHandle(job->thread);
    }
    free(job);
}

/* ------------------------------------------------------------------------- */
/* Test state reset                                                           */
/* ------------------------------------------------------------------------- */

#ifdef WF_WIFI_TEST
void wf_wifi_test_reset_state(void) {
    wf_wifi_test_set_timeouts(WF_SCAN_TIMEOUT_MS, WF_JOIN_TIMEOUT_MS, WF_JOIN_POLL_MS,
                              WF_LOCATION_RECHECK_MS);
    AcquireSRWLockExclusive(&g_pref_lock);
    clear_preferred_locked();
    ReleaseSRWLockExclusive(&g_pref_lock);
    clear_selected_iface();
    HANDLE thread = NULL;
    AcquireSRWLockExclusive(&g_loc_lock);
    g_loc_initialized = 0;
    thread = g_loc_probe_thread;
    g_loc_probe_thread = NULL;
    ReleaseSRWLockExclusive(&g_loc_lock);
    if (thread != NULL) {
        WaitForSingleObject(thread, 5000);
        CloseHandle(thread);
    }
    AcquireSRWLockExclusive(&g_loc_lock);
    g_loc_initialized = 0;
    g_loc_status = WF_LOCATION_UNKNOWN;
    g_loc_last_probe = 0;
    g_loc_generation = 0;
    g_loc_probe_wanted = 0;
    g_loc_probe_running = 0;
    g_test_fail_probe_thread = 0;
    g_loc_probe_thread = NULL;
    ReleaseSRWLockExclusive(&g_loc_lock);
}
#endif
