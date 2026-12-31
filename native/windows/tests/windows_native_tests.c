/*
 * Native tests for native/windows/wifi.c and native/windows/sys.c.
 *
 * Wi-Fi tests install a fake WLAN function table (no Wi-Fi hardware needed)
 * and exercise scan, dBm, security/PHY mapping, profile-SSID matching,
 * Location consent denied -> granted, join success/failure/timeout and adapter
 * removal. The last group calls the real Windows APIs (WLAN API, registry,
 * named mutex, log files) on the runner.
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif

#include "../wifi_internal.h"
#include "../../whyfy.h"

#include <windows.h>
#include <shellapi.h>
#include <wlanapi.h>

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#ifndef ERROR_NDIS_DOT11_POWER_STATE_INVALID
#define ERROR_NDIS_DOT11_POWER_STATE_INVALID ((DWORD)0x80342002UL)
#endif

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(expr)                                                            \
    do {                                                                       \
        g_checks++;                                                            \
        if (!(expr)) {                                                         \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr);             \
            g_failures++;                                                      \
        }                                                                      \
    } while (0)

#define CHECK_I(actual, expected)                                              \
    do {                                                                       \
        long long _a = (long long)(actual);                                    \
        long long _e = (long long)(expected);                                  \
        g_checks++;                                                            \
        if (_a != _e) {                                                        \
            printf("FAIL %s:%d: %s = %lld, expected %lld\n", __FILE__, __LINE__, \
                   #actual, _a, _e);                                           \
            g_failures++;                                                      \
        }                                                                      \
    } while (0)

/* ------------------------------------------------------------------------- */
/* Fake WLAN API                                                              */
/* ------------------------------------------------------------------------- */

#define FAKE_MAX_IFACES 4
#define FAKE_MAX_BSS 16
#define FAKE_MAX_PROFILES 16
#define FAKE_MAX_IE 256
#define FAKE_XML_CHARS 2048

typedef struct {
    GUID guid;
    WCHAR description[128];
    WLAN_INTERFACE_STATE state;
    int radio; /* 1 on, 0 off, -1 unknown */
} FakeIface;

typedef struct {
    uint8_t ssid[32];
    uint32_t ssid_len;
    UCHAR bssid[6];
    LONG rssi;
    DOT11_PHY_TYPE phy;
    USHORT capability;
    uint8_t ie[FAKE_MAX_IE];
    size_t ie_len;
} FakeBss;

typedef struct {
    GUID iface;
    WCHAR name[256];
    WCHAR xml[FAKE_XML_CHARS];
    DWORD error;
} FakeProfile;

typedef enum {
    FAKE_SCAN_COMPLETE = 0,
    FAKE_SCAN_FAIL,
    FAKE_SCAN_NONE,
    FAKE_SCAN_REMOVE
} FakeScanMode;

typedef enum {
    FAKE_CONNECT_OK = 0,
    FAKE_CONNECT_LATE,
    FAKE_CONNECT_TIMEOUT,
    FAKE_CONNECT_NOTIFY_FAIL,
    FAKE_CONNECT_REMOVE,
    FAKE_CONNECT_NOTIFY_OTHER_THEN_OK,
    FAKE_CONNECT_NOTIFY_FAIL_SSID_ONLY,
    FAKE_CONNECT_NOTIFY_FAIL_PROFILE_ONLY,
    FAKE_CONNECT_DISCONNECTED,
    FAKE_CONNECT_RADIO_OFF,
    FAKE_CONNECT_OTHER_SSID,
    FAKE_CONNECT_NOTIFY_COMPLETE_FAIL,
    FAKE_CONNECT_OLD_DISCONNECT_DIFF_PROFILE,
    FAKE_CONNECT_OLD_DISCONNECT_SAME_PROFILE,
    FAKE_CONNECT_DISCONNECT_NO_IDS,
    FAKE_CONNECT_DISCONNECT_BEFORE_START
} FakeConnectMode;

typedef struct {
    DWORD open_error;
    DWORD enum_error;
    DWORD register_error;

    int iface_count;
    FakeIface ifaces[FAKE_MAX_IFACES];

    FakeScanMode scan_mode;
    DWORD scan_error;
    int scan_delay_ms;

    DWORD bss_error;
    int bss_count;
    FakeBss bss[FAKE_MAX_BSS];

    int conn_access_denied;
    DWORD conn_denied_mask;
    int query_current_delay_ms;
    int conn_connected;
    uint8_t conn_ssid[32];
    uint32_t conn_ssid_len;
    UCHAR conn_bssid[6];
    DOT11_PHY_TYPE conn_phy;
    WLAN_SECURITY_ATTRIBUTES conn_sec;
    ULONG conn_quality;
    DWORD rssi_error;
    LONG rssi_value;

    int profile_count;
    FakeProfile profiles[FAKE_MAX_PROFILES];
    DWORD profile_list_error;

    FakeConnectMode connect_mode;
    DWORD connect_error;
    int connect_late_polls;
    int32_t connect_fail_reason;
    volatile LONG connect_started;
    FakeConnectMode active_connect_mode;
    int connect_late_left;
    volatile LONG pending_disconnect_notify;
    volatile LONG pending_old_disconnect;
    volatile LONG pending_connect_delay;
    volatile LONG old_disconnect_notifications;

    WLAN_NOTIFICATION_CALLBACK cb;
    PVOID cb_ctx;
    DWORD registered_source;
    int register_calls;
    int saw_acm;
    int saw_msm;

    int open_calls;
    int close_calls;
    int enum_calls;
    volatile LONG scan_calls;
    volatile LONG bss_calls;
    volatile LONG connect_calls;
    volatile LONG current_queries;
    int query_calls;
    volatile LONG live_handles;
    volatile LONG live_allocs;

    GUID last_scan_guid;
    GUID last_bss_guid;
    GUID last_current_guid;
    GUID last_connect_guid;
    WCHAR last_connect_profile[256];
    DWORD last_connect_mode;
    DOT11_BSS_TYPE last_connect_bss_type;
    uint8_t last_connect_ssid[32];
    uint32_t last_connect_ssid_len;

    DWORD last_profile_get_input_flags;
    int profile_get_calls;
} FakeState;

static FakeState fake;

static GUID guid_for(int n) {
    GUID g;
    memset(&g, 0, sizeof(g));
    g.Data1 = (DWORD)(0x1000 + n);
    g.Data2 = 0x2000;
    g.Data3 = 0x3000;
    g.Data4[0] = 1;
    g.Data4[1] = 2;
    g.Data4[2] = 3;
    g.Data4[3] = 4;
    g.Data4[4] = 5;
    g.Data4[5] = 6;
    g.Data4[6] = 7;
    g.Data4[7] = (BYTE)(n & 0xFF);
    return g;
}

static void copy_wstr(wchar_t *dst, size_t cap, const wchar_t *src) {
    if (cap == 0) {
        return;
    }
    size_t i = 0;
    while (i + 1 < cap && src[i] != L'\0') {
        dst[i] = src[i];
        ++i;
    }
    dst[i] = L'\0';
}

static void fake_reset(void) {
    memset(&fake, 0, sizeof(fake));
    fake.scan_mode = FAKE_SCAN_COMPLETE;
    fake.connect_mode = FAKE_CONNECT_OK;
    fake.rssi_value = -50;
    fake.conn_sec.bSecurityEnabled = TRUE;
    fake.conn_sec.dot11AuthAlgorithm = DOT11_AUTH_ALGO_RSNA_PSK;
    fake.conn_sec.dot11CipherAlgorithm = DOT11_CIPHER_ALGO_CCMP;
    fake.conn_quality = 80;
    fake.conn_phy = dot11_phy_type_ht;
}

static void fake_add_iface(int index, WLAN_INTERFACE_STATE state, int radio,
                           const wchar_t *description) {
    if (index < 0 || index >= FAKE_MAX_IFACES) {
        return;
    }
    FakeIface *it = &fake.ifaces[index];
    it->guid = guid_for(index + 1);
    copy_wstr(it->description, 128, description);
    it->state = state;
    it->radio = radio;
    if (index + 1 > fake.iface_count) {
        fake.iface_count = index + 1;
    }
}

static void fake_add_profile_guid(GUID iface, const wchar_t *name, const wchar_t *xml,
                                  DWORD error) {
    if (fake.profile_count >= FAKE_MAX_PROFILES) {
        return;
    }
    FakeProfile *p = &fake.profiles[fake.profile_count++];
    memset(p, 0, sizeof(*p));
    p->iface = iface;
    copy_wstr(p->name, 256, name);
    copy_wstr(p->xml, FAKE_XML_CHARS, xml);
    p->error = error;
}

static void fake_add_profile(int iface_index, const wchar_t *name, const wchar_t *xml,
                             DWORD error) {
    fake_add_profile_guid(guid_for(iface_index + 1), name, xml, error);
}

static FakeBss *fake_add_bss(const uint8_t *ssid, size_t ssid_len, LONG rssi,
                                   DOT11_PHY_TYPE phy, USHORT capability) {
    if (fake.bss_count >= FAKE_MAX_BSS) {
        return NULL;
    }
    FakeBss *b = &fake.bss[fake.bss_count++];
    memset(b, 0, sizeof(*b));
    if (ssid != NULL) {
        size_t n = ssid_len < 32 ? ssid_len : 32;
        memcpy(b->ssid, ssid, n);
    }
    b->ssid_len = (uint32_t)ssid_len;
    b->rssi = rssi;
    b->phy = phy;
    b->capability = capability;
    b->bssid[0] = 0xAA;
    b->bssid[1] = 0xBB;
    b->bssid[2] = 0xCC;
    b->bssid[3] = 0xDD;
    b->bssid[4] = 0xEE;
    b->bssid[5] = (UCHAR)(0xF0 + (fake.bss_count & 0x0F));
    return b;
}

static FakeBss *fake_add_bss_s(const char *ssid, LONG rssi, DOT11_PHY_TYPE phy,
                                     USHORT capability) {
    return fake_add_bss((const uint8_t *)ssid, strlen(ssid), rssi, phy, capability);
}

static void fake_set_bss_ie(FakeBss *b, const uint8_t *ie, size_t ie_len) {
    if (b == NULL || ie == NULL || ie_len > FAKE_MAX_IE) {
        return;
    }
    memcpy(b->ie, ie, ie_len);
    b->ie_len = ie_len;
}

static void fake_fire_notification(DWORD code, const GUID *guid, PVOID data, DWORD data_size) {
    WLAN_NOTIFICATION_DATA n;
    memset(&n, 0, sizeof(n));
    n.NotificationSource = WLAN_NOTIFICATION_SOURCE_ACM;
    n.NotificationCode = code;
    if (guid != NULL) {
        n.InterfaceGuid = *guid;
    }
    n.dwDataSize = data_size;
    n.pData = data;
    if (fake.cb != NULL) {
        fake.cb(&n, fake.cb_ctx);
    }
}

static void fake_fire_connection_notify(DWORD code, const GUID *guid,
                                        const uint8_t *ssid, size_t ssid_len,
                                        const wchar_t *profile, int32_t reason) {
    WLAN_CONNECTION_NOTIFICATION_DATA cn;
    memset(&cn, 0, sizeof(cn));
    if (profile != NULL) {
        copy_wstr(cn.strProfileName, WLAN_MAX_NAME_LENGTH, profile);
    }
    size_t len = ssid_len <= 32 ? ssid_len : 32;
    if (ssid != NULL && len > 0) {
        memcpy(cn.dot11Ssid.ucSSID, ssid, len);
    }
    cn.dot11Ssid.uSSIDLength = (ULONG)len;
    cn.wlanReasonCode = (DWORD)reason;
    fake_fire_notification(code, guid, &cn, (DWORD)sizeof(cn));
}

static void *fake_alloc_zero(size_t size) {
    void *p = calloc(1, size);
    if (p != NULL) {
        InterlockedIncrement(&fake.live_allocs);
    }
    return p;
}

static DWORD WINAPI fake_open_handle(DWORD version, PVOID reserved, PDWORD negotiated,
                                     PHANDLE handle) {
    (void)version;
    (void)reserved;
    fake.open_calls++;
    if (fake.open_error != ERROR_SUCCESS) {
        return fake.open_error;
    }
    if (negotiated != NULL) {
        *negotiated = 2;
    }
    if (handle != NULL) {
        *handle = (HANDLE)(uintptr_t)0xF00D;
        InterlockedIncrement(&fake.live_handles);
    }
    return ERROR_SUCCESS;
}

static DWORD WINAPI fake_close_handle(HANDLE handle, PVOID reserved) {
    (void)reserved;
    fake.close_calls++;
    if (handle != NULL) {
        InterlockedDecrement(&fake.live_handles);
    }
    return ERROR_SUCCESS;
}

static VOID WINAPI fake_free_memory(PVOID memory) {
    if (memory != NULL) {
        free(memory);
        InterlockedDecrement(&fake.live_allocs);
    }
}

static DWORD WINAPI fake_enum_interfaces(HANDLE handle, PVOID reserved,
                                         PWLAN_INTERFACE_INFO_LIST *out) {
    (void)handle;
    (void)reserved;
    fake.enum_calls++;
    if (fake.enum_error != ERROR_SUCCESS) {
        return fake.enum_error;
    }
    size_t count = (size_t)fake.iface_count;
    size_t size = offsetof(WLAN_INTERFACE_INFO_LIST, InterfaceInfo) +
                  count * sizeof(WLAN_INTERFACE_INFO);
    WLAN_INTERFACE_INFO_LIST *list = (WLAN_INTERFACE_INFO_LIST *)fake_alloc_zero(size);
    if (list == NULL) {
        return ERROR_NOT_ENOUGH_MEMORY;
    }
    list->dwNumberOfItems = (DWORD)count;
    list->dwIndex = 0;
    for (size_t i = 0; i < count; ++i) {
        WLAN_INTERFACE_INFO *info =
            (WLAN_INTERFACE_INFO *)((uint8_t *)list +
                                    offsetof(WLAN_INTERFACE_INFO_LIST, InterfaceInfo) +
                                    i * sizeof(WLAN_INTERFACE_INFO));
        info->InterfaceGuid = fake.ifaces[i].guid;
        copy_wstr(info->strInterfaceDescription, 256, fake.ifaces[i].description);
        info->isState = fake.ifaces[i].state;
    }
    *out = list;
    return ERROR_SUCCESS;
}

static const FakeIface *find_fake_iface(const GUID *guid) {
    for (int i = 0; i < fake.iface_count; ++i) {
        if (IsEqualGUID(&fake.ifaces[i].guid, guid)) {
            return &fake.ifaces[i];
        }
    }
    return NULL;
}

static void fill_connected_attrs(WLAN_CONNECTION_ATTRIBUTES *attrs) {
    memset(attrs, 0, sizeof(*attrs));
    attrs->isState = wlan_interface_state_connected;
    attrs->wlanConnectionMode = wlan_connection_mode_profile;
    copy_wstr(attrs->strProfileName, WLAN_MAX_NAME_LENGTH, L"Profile");
    uint32_t len = fake.conn_ssid_len <= 32 ? fake.conn_ssid_len : 32;
    attrs->wlanAssociationAttributes.dot11Ssid.uSSIDLength = (ULONG)len;
    memcpy(attrs->wlanAssociationAttributes.dot11Ssid.ucSSID, fake.conn_ssid, len);
    attrs->wlanAssociationAttributes.dot11BssType = dot11_BSS_type_infrastructure;
    memcpy(attrs->wlanAssociationAttributes.dot11Bssid, fake.conn_bssid, 6);
    attrs->wlanAssociationAttributes.dot11PhyType = fake.conn_phy;
    attrs->wlanAssociationAttributes.wlanSignalQuality = fake.conn_quality;
    attrs->wlanSecurityAttributes = fake.conn_sec;
}

static DWORD WINAPI fake_query_interface(HANDLE handle, const GUID *guid,
                                         WLAN_INTF_OPCODE opcode, PVOID reserved,
                                         PDWORD size, PVOID *data,
                                         PWLAN_OPCODE_VALUE_TYPE value_type) {
    (void)handle;
    (void)reserved;
    (void)value_type;
    fake.query_calls++;
    if (opcode == wlan_intf_opcode_radio_state) {
        const FakeIface *it = find_fake_iface(guid);
        if (it == NULL) {
            return ERROR_NOT_FOUND;
        }
        WLAN_RADIO_STATE *rs = (WLAN_RADIO_STATE *)fake_alloc_zero(sizeof(WLAN_RADIO_STATE));
        if (rs == NULL) {
            return ERROR_NOT_ENOUGH_MEMORY;
        }
        rs->dwNumberOfPhys = 1;
        DOT11_RADIO_STATE state = dot11_radio_state_unknown;
        if (it->radio == 1) {
            state = dot11_radio_state_on;
        } else if (it->radio == 0) {
            state = dot11_radio_state_off;
        }
        rs->PhyRadioState[0].dwPhyIndex = 0;
        rs->PhyRadioState[0].dot11SoftwareRadioState = state;
        rs->PhyRadioState[0].dot11HardwareRadioState = state;
        *size = (DWORD)sizeof(WLAN_RADIO_STATE);
        *data = rs;
        return ERROR_SUCCESS;
    }
    if (opcode == wlan_intf_opcode_current_connection) {
        fake.last_current_guid = *guid;
        InterlockedIncrement(&fake.current_queries);
        int iface_index = -1;
        for (int i = 0; i < fake.iface_count; ++i) {
            if (IsEqualGUID(&fake.ifaces[i].guid, guid)) {
                iface_index = i;
                break;
            }
        }
        int denied = fake.conn_access_denied ||
                     (iface_index >= 0 &&
                      (fake.conn_denied_mask & (1u << (unsigned)iface_index)) != 0);
        if (fake.query_current_delay_ms > 0) {
            Sleep((DWORD)fake.query_current_delay_ms);
        }
        if (denied) {
            *data = NULL;
            return ERROR_ACCESS_DENIED;
        }
        if (InterlockedExchange(&fake.pending_disconnect_notify, 0)) {
            fake_fire_connection_notify(wlan_notification_acm_disconnected, guid,
                                        fake.last_connect_ssid, fake.last_connect_ssid_len,
                                        fake.last_connect_profile, fake.connect_fail_reason);
            return ERROR_INVALID_STATE;
        }
        if (InterlockedExchange(&fake.pending_old_disconnect, 0)) {
            /* Delivered after WlanConnect returned (the target connection has
             * started) but before the target is reported connected, so the
             * worker must decide whether the old-network disconnect belongs to
             * this join before it can observe success. */
            InterlockedIncrement(&fake.old_disconnect_notifications);
            if (fake.active_connect_mode == FAKE_CONNECT_OLD_DISCONNECT_DIFF_PROFILE) {
                fake_fire_connection_notify(wlan_notification_acm_disconnected, guid,
                                            (const uint8_t *)"OldNet", 6, L"OtherProfile", 0);
            } else if (fake.active_connect_mode == FAKE_CONNECT_OLD_DISCONNECT_SAME_PROFILE) {
                fake_fire_connection_notify(wlan_notification_acm_disconnected, guid,
                                            (const uint8_t *)"OldNet", 6,
                                            fake.last_connect_profile, 0);
            } else {
                fake_fire_connection_notify(wlan_notification_acm_disconnected, guid, NULL, 0,
                                            L"", 0);
            }
            return ERROR_INVALID_STATE;
        }
        if (InterlockedExchange(&fake.pending_connect_delay, 0)) {
            fake.conn_connected = 1;
            return ERROR_INVALID_STATE;
        }
        if (InterlockedCompareExchange(&fake.connect_started, 0, 0)) {
            if (fake.active_connect_mode == FAKE_CONNECT_LATE) {
                if (fake.connect_late_left > 0) {
                    fake.connect_late_left--;
                    return ERROR_INVALID_STATE;
                }
                /* Connected target is in fake.conn_* now. */
            } else if (fake.active_connect_mode != FAKE_CONNECT_OK &&
                       fake.active_connect_mode != FAKE_CONNECT_NOTIFY_OTHER_THEN_OK &&
                       fake.active_connect_mode != FAKE_CONNECT_OTHER_SSID &&
                       fake.active_connect_mode != FAKE_CONNECT_OLD_DISCONNECT_DIFF_PROFILE &&
                       fake.active_connect_mode != FAKE_CONNECT_OLD_DISCONNECT_SAME_PROFILE &&
                       fake.active_connect_mode != FAKE_CONNECT_DISCONNECT_NO_IDS &&
                       fake.active_connect_mode != FAKE_CONNECT_DISCONNECT_BEFORE_START) {
                return ERROR_INVALID_STATE;
            }
        }
        if (!fake.conn_connected) {
            return ERROR_INVALID_STATE;
        }
        WLAN_CONNECTION_ATTRIBUTES *attrs =
            (WLAN_CONNECTION_ATTRIBUTES *)fake_alloc_zero(sizeof(WLAN_CONNECTION_ATTRIBUTES));
        if (attrs == NULL) {
            return ERROR_NOT_ENOUGH_MEMORY;
        }
        fill_connected_attrs(attrs);
        *size = (DWORD)sizeof(*attrs);
        *data = attrs;
        return ERROR_SUCCESS;
    }
    if (opcode == wlan_intf_opcode_rssi) {
        if (fake.rssi_error != ERROR_SUCCESS) {
            return fake.rssi_error;
        }
        LONG *value = (LONG *)fake_alloc_zero(sizeof(LONG));
        if (value == NULL) {
            return ERROR_NOT_ENOUGH_MEMORY;
        }
        *value = fake.rssi_value;
        *size = (DWORD)sizeof(LONG);
        *data = value;
        return ERROR_SUCCESS;
    }
    return ERROR_INVALID_PARAMETER;
}

static DWORD WINAPI fake_scan(HANDLE handle, const GUID *guid, PDOT11_SSID ssid,
                              PWLAN_RAW_DATA ie, PVOID reserved) {
    (void)handle;
    (void)ssid;
    (void)ie;
    (void)reserved;
    fake.last_scan_guid = *guid;
    InterlockedIncrement(&fake.scan_calls);
    if (fake.scan_error != ERROR_SUCCESS) {
        return fake.scan_error;
    }
    if (fake.scan_delay_ms > 0) {
        Sleep((DWORD)fake.scan_delay_ms);
    }
    switch (fake.scan_mode) {
        case FAKE_SCAN_COMPLETE:
            fake_fire_notification(wlan_notification_acm_scan_complete, guid, NULL, 0);
            break;
        case FAKE_SCAN_FAIL:
            fake_fire_notification(wlan_notification_acm_scan_fail, guid, NULL, 0);
            break;
        case FAKE_SCAN_REMOVE:
            fake_fire_notification(wlan_notification_acm_interface_removal, guid, NULL, 0);
            break;
        case FAKE_SCAN_NONE:
        default:
            break;
    }
    return ERROR_SUCCESS;
}

static DWORD WINAPI fake_get_bss_list(HANDLE handle, const GUID *guid, PDOT11_SSID ssid,
                                      DOT11_BSS_TYPE bss_type, BOOL security,
                                      PVOID reserved, PWLAN_BSS_LIST *out) {
    (void)handle;
    (void)ssid;
    (void)bss_type;
    (void)security;
    (void)reserved;
    InterlockedIncrement(&fake.bss_calls);
    fake.last_bss_guid = *guid;
    if (fake.bss_error != ERROR_SUCCESS) {
        return fake.bss_error;
    }
    size_t n = (size_t)fake.bss_count;
    size_t entries_bytes = n * sizeof(WLAN_BSS_ENTRY);
    size_t total_ie = 0;
    for (size_t i = 0; i < n; ++i) {
        total_ie += fake.bss[i].ie_len;
    }
    size_t header = offsetof(WLAN_BSS_LIST, wlanBssEntries);
    size_t total = header + entries_bytes + total_ie;
    WLAN_BSS_LIST *list = (WLAN_BSS_LIST *)fake_alloc_zero(total);
    if (list == NULL) {
        return ERROR_NOT_ENOUGH_MEMORY;
    }
    list->dwTotalSize = (DWORD)total;
    list->dwNumberOfItems = (DWORD)n;
    uint8_t *base = (uint8_t *)list + header;
    uint8_t *ie_dest = base + entries_bytes;
    for (size_t i = 0; i < n; ++i) {
        WLAN_BSS_ENTRY *e = (WLAN_BSS_ENTRY *)(base + i * sizeof(WLAN_BSS_ENTRY));
        const FakeBss *src = &fake.bss[i];
        uint32_t copied = src->ssid_len < 32 ? src->ssid_len : 32;
        e->dot11Ssid.uSSIDLength = (ULONG)src->ssid_len;
        memcpy(e->dot11Ssid.ucSSID, src->ssid, copied);
        memcpy(e->dot11Bssid, src->bssid, 6);
        e->lRssi = src->rssi;
        e->dot11BssPhyType = src->phy;
        e->usCapabilityInformation = src->capability;
        if (src->ie_len > 0) {
            memcpy(ie_dest, src->ie, src->ie_len);
            e->ulIeOffset = (ULONG)((uint8_t *)ie_dest - (uint8_t *)e);
            e->ulIeSize = (ULONG)src->ie_len;
            ie_dest += src->ie_len;
        }
    }
    *out = list;
    return ERROR_SUCCESS;
}

static DWORD WINAPI fake_register_notification(HANDLE handle, DWORD source,
                                               BOOL ignore_duplicate,
                                               WLAN_NOTIFICATION_CALLBACK cb, PVOID ctx,
                                               PVOID reserved, PDWORD previous) {
    (void)handle;
    (void)ignore_duplicate;
    (void)reserved;
    (void)previous;
    fake.register_calls++;
    fake.registered_source = source;
    if (source & WLAN_NOTIFICATION_SOURCE_ACM) {
        fake.saw_acm = 1;
    }
    if (source & WLAN_NOTIFICATION_SOURCE_MSM) {
        fake.saw_msm = 1;
    }
    if (source == WLAN_NOTIFICATION_SOURCE_NONE) {
        fake.cb = NULL;
        fake.cb_ctx = NULL;
        return ERROR_SUCCESS;
    }
    if (fake.register_error != ERROR_SUCCESS) {
        return fake.register_error;
    }
    fake.cb = cb;
    fake.cb_ctx = ctx;
    return ERROR_SUCCESS;
}

static DWORD WINAPI fake_get_profile_list(HANDLE handle, const GUID *guid, PVOID reserved,
                                          PWLAN_PROFILE_INFO_LIST *out) {
    (void)handle;
    (void)reserved;
    if (fake.profile_list_error != ERROR_SUCCESS) {
        return fake.profile_list_error;
    }
    size_t count = 0;
    for (int i = 0; i < fake.profile_count; ++i) {
        if (IsEqualGUID(&fake.profiles[i].iface, guid)) {
            ++count;
        }
    }
    size_t size = offsetof(WLAN_PROFILE_INFO_LIST, ProfileInfo) +
                  count * sizeof(WLAN_PROFILE_INFO);
    WLAN_PROFILE_INFO_LIST *list = (WLAN_PROFILE_INFO_LIST *)fake_alloc_zero(size);
    if (list == NULL) {
        return ERROR_NOT_ENOUGH_MEMORY;
    }
    list->dwNumberOfItems = (DWORD)count;
    size_t idx = 0;
    for (int i = 0; i < fake.profile_count; ++i) {
        if (!IsEqualGUID(&fake.profiles[i].iface, guid)) {
            continue;
        }
        WLAN_PROFILE_INFO *pi =
            (WLAN_PROFILE_INFO *)((uint8_t *)list +
                                  offsetof(WLAN_PROFILE_INFO_LIST, ProfileInfo) +
                                  idx * sizeof(WLAN_PROFILE_INFO));
        copy_wstr(pi->strProfileName, WLAN_MAX_NAME_LENGTH, fake.profiles[i].name);
        pi->dwFlags = 0;
        ++idx;
    }
    *out = list;
    return ERROR_SUCCESS;
}

static DWORD WINAPI fake_get_profile(HANDLE handle, const GUID *guid, LPCWSTR name,
                                     PVOID reserved, LPWSTR *xml, DWORD *flags,
                                     DWORD *granted_access) {
    (void)handle;
    (void)reserved;
    fake.profile_get_calls++;
    if (flags != NULL) {
        fake.last_profile_get_input_flags = *flags;
    }
    if (fake.profile_list_error != ERROR_SUCCESS) {
        return fake.profile_list_error;
    }
    for (int i = 0; i < fake.profile_count; ++i) {
        FakeProfile *p = &fake.profiles[i];
        if (!IsEqualGUID(&p->iface, guid)) {
            continue;
        }
        if (CompareStringOrdinal(name, -1, p->name, -1, FALSE) != CSTR_EQUAL) {
            continue;
        }
        if (p->error != ERROR_SUCCESS) {
            return p->error;
        }
        size_t len = wcslen(p->xml);
        LPWSTR copy = (LPWSTR)fake_alloc_zero((len + 1) * sizeof(wchar_t));
        if (copy == NULL) {
            return ERROR_NOT_ENOUGH_MEMORY;
        }
        memcpy(copy, p->xml, (len + 1) * sizeof(wchar_t));
        *xml = copy;
        if (flags != NULL) {
            *flags = 0;
        }
        if (granted_access != NULL) {
            *granted_access = WLAN_READ_ACCESS | WLAN_EXECUTE_ACCESS;
        }
        return ERROR_SUCCESS;
    }
    return ERROR_NOT_FOUND;
}

static void fake_mark_iface_connected(const GUID *guid) {
    for (int i = 0; i < fake.iface_count; ++i) {
        if (IsEqualGUID(&fake.ifaces[i].guid, guid)) {
            fake.ifaces[i].state = wlan_interface_state_connected;
        }
    }
}

static DWORD WINAPI fake_connect(HANDLE handle, const GUID *guid,
                                 const PWLAN_CONNECTION_PARAMETERS params, PVOID reserved) {
    (void)handle;
    (void)reserved;
    InterlockedIncrement(&fake.connect_calls);
    fake.last_connect_guid = *guid;
    fake.last_connect_mode = (DWORD)params->wlanConnectionMode;
    fake.last_connect_bss_type = params->dot11BssType;
    copy_wstr(fake.last_connect_profile, 256, params->strProfile);
    memset(fake.last_connect_ssid, 0, sizeof(fake.last_connect_ssid));
    fake.last_connect_ssid_len = 0;
    if (params->pDot11Ssid != NULL) {
        uint32_t len = params->pDot11Ssid->uSSIDLength;
        if (len > 32) {
            len = 32;
        }
        memcpy(fake.last_connect_ssid, params->pDot11Ssid->ucSSID, len);
        fake.last_connect_ssid_len = len;
    }
    if (fake.connect_error != ERROR_SUCCESS) {
        return fake.connect_error;
    }
    InterlockedExchange((volatile LONG *)&fake.connect_started, 1);
    fake.active_connect_mode = fake.connect_mode;
    fake.conn_access_denied = 0;
    fake.conn_connected = 0;
    memset(fake.conn_ssid, 0, sizeof(fake.conn_ssid));
    fake.conn_ssid_len = fake.last_connect_ssid_len;
    memcpy(fake.conn_ssid, fake.last_connect_ssid, fake.conn_ssid_len);
    fake.conn_bssid[0] = 0x10;
    fake.conn_bssid[1] = 0x20;
    fake.conn_bssid[2] = 0x30;
    fake.conn_bssid[3] = 0x40;
    fake.conn_bssid[4] = 0x50;
    fake.conn_bssid[5] = 0x60;
    fake.conn_phy = dot11_phy_type_vht;
    fake.conn_sec.bSecurityEnabled = TRUE;
    fake.conn_sec.bOneXEnabled = FALSE;
    fake.conn_sec.dot11AuthAlgorithm = DOT11_AUTH_ALGO_RSNA_PSK;
    fake.conn_sec.dot11CipherAlgorithm = DOT11_CIPHER_ALGO_CCMP;
    fake.conn_quality = 80;
    switch (fake.connect_mode) {
        case FAKE_CONNECT_OK:
            fake.conn_connected = 1;
            fake_fire_connection_notify(wlan_notification_acm_connection_complete, guid,
                                        fake.last_connect_ssid, fake.last_connect_ssid_len,
                                        fake.last_connect_profile, 0);
            break;
        case FAKE_CONNECT_LATE:
            fake.conn_connected = 1;
            fake.connect_late_left = fake.connect_late_polls;
            break;
        case FAKE_CONNECT_NOTIFY_FAIL:
            fake_fire_connection_notify(wlan_notification_acm_connection_attempt_fail, guid,
                                        fake.last_connect_ssid, fake.last_connect_ssid_len,
                                        fake.last_connect_profile, fake.connect_fail_reason);
            break;
        case FAKE_CONNECT_NOTIFY_OTHER_THEN_OK:
            fake_fire_connection_notify(wlan_notification_acm_connection_attempt_fail, guid,
                                        (const uint8_t *)"OtherNet", 8, L"OtherProfile", 229);
            fake.conn_connected = 1;
            fake_fire_connection_notify(wlan_notification_acm_connection_complete, guid,
                                        fake.last_connect_ssid, fake.last_connect_ssid_len,
                                        fake.last_connect_profile, 0);
            break;
        case FAKE_CONNECT_NOTIFY_FAIL_SSID_ONLY:
            fake_fire_connection_notify(wlan_notification_acm_connection_attempt_fail, guid,
                                        fake.last_connect_ssid, fake.last_connect_ssid_len,
                                        L"OtherProfile", fake.connect_fail_reason);
            break;
        case FAKE_CONNECT_NOTIFY_FAIL_PROFILE_ONLY:
            fake_fire_connection_notify(wlan_notification_acm_connection_attempt_fail, guid,
                                        NULL, 0, fake.last_connect_profile,
                                        fake.connect_fail_reason);
            break;
        case FAKE_CONNECT_DISCONNECTED:
            /* Delivered on the first current_connection query after
             * WlanConnect returned, when the target connection has started. */
            InterlockedExchange(&fake.pending_disconnect_notify, 1);
            break;
        case FAKE_CONNECT_OLD_DISCONNECT_DIFF_PROFILE:
        case FAKE_CONNECT_OLD_DISCONNECT_SAME_PROFILE:
        case FAKE_CONNECT_DISCONNECT_NO_IDS:
            /* Fired on the next current_connection query once the target
             * connection has started, while the target still reports not
             * connected. */
            fake.conn_connected = 1;
            InterlockedExchange(&fake.pending_old_disconnect, 1);
            break;
        case FAKE_CONNECT_DISCONNECT_BEFORE_START:
            /* Arrives inside WlanConnect, before the worker marks the target
             * connection as started; connection completes only after a later
             * poll so the worker sees the notification first. */
            InterlockedIncrement(&fake.old_disconnect_notifications);
            fake_fire_connection_notify(wlan_notification_acm_disconnected, guid,
                                        fake.last_connect_ssid, fake.last_connect_ssid_len,
                                        fake.last_connect_profile, 231);
            fake.conn_connected = 0;
            InterlockedExchange(&fake.pending_connect_delay, 1);
            break;
        case FAKE_CONNECT_RADIO_OFF:
            for (int i = 0; i < fake.iface_count; ++i) {
                if (IsEqualGUID(&fake.ifaces[i].guid, guid)) {
                    fake.ifaces[i].radio = 0;
                }
            }
            break;
        case FAKE_CONNECT_OTHER_SSID:
            fake.conn_connected = 1;
            memcpy(fake.conn_ssid, "OtherNet", 8);
            fake.conn_ssid_len = 8;
            break;
        case FAKE_CONNECT_NOTIFY_COMPLETE_FAIL:
            fake_fire_connection_notify(wlan_notification_acm_connection_complete, guid,
                                        fake.last_connect_ssid, fake.last_connect_ssid_len,
                                        fake.last_connect_profile, fake.connect_fail_reason);
            break;
        case FAKE_CONNECT_REMOVE:
            fake_fire_notification(wlan_notification_acm_interface_removal, guid, NULL, 0);
            break;
        case FAKE_CONNECT_TIMEOUT:
        default:
            break;
    }
    if (fake.conn_connected) {
        fake_mark_iface_connected(guid);
    }
    return ERROR_SUCCESS;
}

typedef struct {
    int kind; /* 0 connection notification, 1 scan notification */
    DWORD code;
    GUID guid;
    uint8_t ssid[32];
    uint32_t ssid_len;
    wchar_t profile[256];
    int32_t reason;
    int delay_ms;
} AsyncNotifyCtx;

static DWORD WINAPI async_notify_thread(LPVOID param) {
    AsyncNotifyCtx *ctx = (AsyncNotifyCtx *)param;
    if (ctx->delay_ms > 0) {
        Sleep((DWORD)ctx->delay_ms);
    }
    if (ctx->kind == 0) {
        fake_fire_connection_notify(ctx->code, &ctx->guid, ctx->ssid, ctx->ssid_len,
                                    ctx->profile, ctx->reason);
    } else {
        fake_fire_notification(ctx->code, &ctx->guid, NULL, 0);
    }
    return 0;
}

static int run_async_notify(AsyncNotifyCtx *ctx) {
    HANDLE thread = CreateThread(NULL, 0, async_notify_thread, ctx, 0, NULL);
    if (thread == NULL) {
        return 0;
    }
    DWORD wait = WaitForSingleObject(thread, 5000);
    CloseHandle(thread);
    return wait == WAIT_OBJECT_0;
}

static const WfWlanOps g_fake_ops = {
    fake_open_handle,
    fake_close_handle,
    fake_free_memory,
    fake_enum_interfaces,
    fake_query_interface,
    fake_scan,
    fake_get_bss_list,
    fake_register_notification,
    fake_get_profile_list,
    fake_get_profile,
    fake_connect,
};

static void check_fake_balanced(const char *where) {
    LONG handles = InterlockedCompareExchange(&fake.live_handles, 0, 0);
    LONG allocs = InterlockedCompareExchange(&fake.live_allocs, 0, 0);
    g_checks += 2;
    if (handles != 0) {
        printf("FAIL %s: %ld WLAN handle(s) still open\n", where, (long)handles);
        g_failures++;
    }
    if (allocs != 0) {
        printf("FAIL %s: %ld WLAN allocation(s) still live\n", where, (long)allocs);
        g_failures++;
    }
}

static void reset_all(void) {
    wf_wifi_test_reset_state();
    check_fake_balanced("reset_all");
    fake_reset();
    wf_wifi_test_set_ops(&g_fake_ops);
}

/* ------------------------------------------------------------------------- */
/* Test helpers                                                               */
/* ------------------------------------------------------------------------- */

static int32_t wait_scan(uint64_t handle, int timeout_ms) {
    ULONGLONG deadline = GetTickCount64() + (ULONGLONG)timeout_ms;
    for (;;) {
        int32_t state = wf_scan_poll(handle);
        if (state != WF_SCAN_PENDING) {
            return state;
        }
        if (GetTickCount64() >= deadline) {
            return -999;
        }
        Sleep(2);
    }
}

static int32_t wait_join(uint64_t handle, int timeout_ms) {
    ULONGLONG deadline = GetTickCount64() + (ULONGLONG)timeout_ms;
    for (;;) {
        int32_t state = wf_join_poll(handle);
        if (state != WF_JOIN_PENDING) {
            return state;
        }
        if (GetTickCount64() >= deadline) {
            return -999;
        }
        Sleep(2);
    }
}

static int32_t wait_location(int32_t expected, int timeout_ms) {
    ULONGLONG deadline = GetTickCount64() + (ULONGLONG)timeout_ms;
    for (;;) {
        int32_t state = wf_location_status();
        if (state == expected) {
            return state;
        }
        if (GetTickCount64() >= deadline) {
            return state;
        }
        Sleep(5);
    }
}

static int32_t wait_location_known(int timeout_ms) {
    ULONGLONG deadline = GetTickCount64() + (ULONGLONG)timeout_ms;
    for (;;) {
        int32_t state = wf_location_status();
        if (state != WF_LOCATION_UNKNOWN) {
            return state;
        }
        if (GetTickCount64() >= deadline) {
            return state;
        }
        Sleep(5);
    }
}

static int wait_counter_ge(volatile LONG *counter, LONG min_value, int timeout_ms) {
    ULONGLONG deadline = GetTickCount64() + (ULONGLONG)timeout_ms;
    for (;;) {
        if (InterlockedCompareExchange(counter, 0, 0) >= min_value) {
            return 1;
        }
        if (GetTickCount64() >= deadline) {
            return 0;
        }
        Sleep(2);
    }
}

static void ssid_hex(const uint8_t *ssid, size_t len, wchar_t *out, size_t out_cap) {
    static const wchar_t digits[] = L"0123456789abcdef";
    size_t p = 0;
    for (size_t i = 0; i < len && p + 2 < out_cap; ++i) {
        out[p++] = digits[(ssid[i] >> 4) & 0x0F];
        out[p++] = digits[ssid[i] & 0x0F];
    }
    if (out_cap > 0) {
        out[p < out_cap ? p : out_cap - 1] = L'\0';
    }
}

static void make_profile_xml_hex(wchar_t *out, size_t cap, const uint8_t *ssid, size_t len,
                                 int ibss) {
    wchar_t hex[80];
    ssid_hex(ssid, len, hex, 80);
    _snwprintf(out, cap,
               L"<?xml version=\"1.0\"?><WLANProfile xmlns=\"http://www.microsoft.com/networking/WLAN/profile/v1\">"
               L"<name>Different Profile Name</name><SSIDConfig><SSID><hex>%ls</hex><name>ignored</name></SSID></SSIDConfig>"
               L"<MSM><connectionType>%ls</connectionType><security><sharedKey><keyMaterial>SECRET</keyMaterial></sharedKey></security></MSM></WLANProfile>",
               hex, ibss ? L"IBSS" : L"ESS");
    out[cap - 1] = L'\0';
}

static void make_profile_xml_name(wchar_t *out, size_t cap, const wchar_t *raw_xml_name) {
    _snwprintf(out, cap,
               L"<WLANProfile><SSIDConfig><SSID><name>%ls</name></SSID></SSIDConfig></WLANProfile>",
               raw_xml_name);
    out[cap - 1] = L'\0';
}

static void make_profile_xml_multi(wchar_t *out, size_t cap,
                                   const uint8_t *a, size_t alen,
                                   const uint8_t *b, size_t blen,
                                   const uint8_t *c, size_t clen) {
    wchar_t ha[80], hb[80], hc[80];
    ssid_hex(a, alen, ha, 80);
    ssid_hex(b, blen, hb, 80);
    ssid_hex(c, clen, hc, 80);
    _snwprintf(out, cap,
               L"<WLANProfile><SSIDConfig>"
               L"<SSID><hex>%ls</hex></SSID>"
               L"<SSID><hex>%ls</hex></SSID>"
               L"</SSIDConfig>"
               L"<SSIDConfig>"
               L"<SSID><hex>%ls</hex></SSID>"
               L"<SSIDPrefix><hex>505245464958</hex></SSIDPrefix>"
               L"</SSIDConfig>"
               L"<MSM><connectionType>ESS</connectionType></MSM></WLANProfile>",
               ha, hb, hc);
    out[cap - 1] = L'\0';
}

static void make_rsn_ie_psk(uint8_t *ie, size_t *len) {
    static const uint8_t v[] = {
        48, 18, 1, 0, 0x00, 0x0F, 0xAC, 0x04, 1, 0, 0x00, 0x0F, 0xAC, 0x04,
        1, 0, 0x00, 0x0F, 0xAC, 0x02};
    memcpy(ie, v, sizeof(v));
    *len = sizeof(v);
}

static void make_rsn_ie_akm(uint8_t akm_type, uint8_t *ie, size_t *len) {
    uint8_t body[] = {48, 18, 1, 0, 0x00, 0x0F, 0xAC, 0x04, 1, 0,
                      0x00, 0x0F, 0xAC, 0x04, 1, 0, 0x00, 0x0F, 0xAC, akm_type};
    memcpy(ie, body, sizeof(body));
    *len = sizeof(body);
}

static void make_wpa_ie(uint8_t akm_type, uint8_t *ie, size_t *len) {
    uint8_t body[] = {221, 22, 0x00, 0x50, 0xF2, 0x01, 1, 0, 0x00, 0x50, 0xF2, 0x02,
                      1, 0, 0x00, 0x50, 0xF2, 0x02, 1, 0, 0x00, 0x50, 0xF2, akm_type};
    memcpy(ie, body, sizeof(body));
    *len = sizeof(body);
}

/* ------------------------------------------------------------------------- */
/* Simulated Wi-Fi tests                                                      */
/* ------------------------------------------------------------------------- */

static void test_scan_results_dbm_and_security(void) {
    reset_all();
    fake_add_iface(0, wlan_interface_state_connected, 1, L"Test Wi-Fi");
    fake.scan_mode = FAKE_SCAN_COMPLETE;

    uint8_t rsn[64];
    size_t rsn_len = 0;
    make_rsn_ie_psk(rsn, &rsn_len);

    FakeBss *b = fake_add_bss_s("OpenCafe", -42, dot11_phy_type_ofdm, 0);
    CHECK(b != NULL);

    b = fake_add_bss_s("Wpa2Net", -55, dot11_phy_type_ht, 0x0010);
    make_rsn_ie_psk(rsn, &rsn_len);
    fake_set_bss_ie(b, rsn, rsn_len);

    b = fake_add_bss_s("Wpa2Net", -61, dot11_phy_type_vht, 0x0010);
    make_rsn_ie_psk(rsn, &rsn_len);
    fake_set_bss_ie(b, rsn, rsn_len);

    b = fake_add_bss_s("LegacyWpa", -70, dot11_phy_type_erp, 0x0010);
    make_wpa_ie(2, rsn, &rsn_len);
    fake_set_bss_ie(b, rsn, rsn_len);

    b = fake_add_bss_s("Wpa3Net", -48, (DOT11_PHY_TYPE)10, 0x0010);
    make_rsn_ie_akm(8, rsn, &rsn_len);
    fake_set_bss_ie(b, rsn, rsn_len);

    b = fake_add_bss_s("OweNet", -60, dot11_phy_type_ht, 0x0010);
    make_rsn_ie_akm(18, rsn, &rsn_len);
    fake_set_bss_ie(b, rsn, rsn_len);

    b = fake_add_bss_s("EntNet", -65, dot11_phy_type_ht, 0x0010);
    make_rsn_ie_akm(1, rsn, &rsn_len);
    fake_set_bss_ie(b, rsn, rsn_len);

    b = fake_add_bss_s("Wpa3Ent", -50, dot11_phy_type_ht, 0x0010);
    make_rsn_ie_akm(5, rsn, &rsn_len);
    fake_set_bss_ie(b, rsn, rsn_len);

    b = fake_add_bss_s("WpaEnt", -66, dot11_phy_type_ht, 0x0010);
    make_wpa_ie(1, rsn, &rsn_len);
    fake_set_bss_ie(b, rsn, rsn_len);

    fake_add_bss_s("WepNet", -80, dot11_phy_type_erp, 0x0010);

    const uint8_t cafe[] = {'C', 'a', 'f', 0xC3, 0xA9};
    fake_add_bss(cafe, sizeof(cafe), -63, dot11_phy_type_ht, 0);

    fake_add_bss(NULL, 0, -30, dot11_phy_type_ht, 0); /* hidden */
    const uint8_t bad_utf8[] = {0xFF, 0xFE};
    fake_add_bss(bad_utf8, sizeof(bad_utf8), -31, dot11_phy_type_ht, 0);
    const uint8_t redacted[] = "<redacted>";
    fake_add_bss(redacted, sizeof(redacted) - 1, -32, dot11_phy_type_ht, 0);
    uint8_t too_long[32];
    memset(too_long, 'x', sizeof(too_long));
    fake_add_bss(too_long, 33, -33, dot11_phy_type_ht, 0);

    uint64_t h = wf_scan_start();
    CHECK(h != 0);
    CHECK_I(wait_scan(h, 2000), WF_SCAN_DONE);
    CHECK_I(wf_scan_count(h), 11);
    CHECK_I(fake.scan_calls, 1);
    CHECK_I(fake.bss_calls, 1);
    CHECK(fake.saw_acm);
    CHECK(!fake.saw_msm);

    uint8_t ssid[WF_SSID_CAP];
    uint8_t bssid[WF_BSSID_CAP];
    uint64_t sl = 0, bl = 0;
    int32_t rssi = 0, phy = 0, sec = 0;

    CHECK_I(wf_scan_at(h, 0, ssid, sizeof(ssid), &sl, bssid, sizeof(bssid), &bl, &rssi,
                       &phy, &sec),
            0);
    CHECK(sl == 8 && memcmp(ssid, "OpenCafe", 8) == 0);
    CHECK(bl == 17 && memcmp(bssid, "aa:bb:cc:dd:ee:f1", 17) == 0);
    CHECK_I(rssi, -42);
    CHECK_I(phy, WF_PHY_11A);
    CHECK_I(sec, WF_SECURITY_OPEN);

    CHECK_I(wf_scan_at(h, 1, ssid, sizeof(ssid), &sl, bssid, sizeof(bssid), &bl, &rssi,
                       &phy, &sec),
            0);
    CHECK(sl == 7 && memcmp(ssid, "Wpa2Net", 7) == 0);
    CHECK_I(rssi, -55);
    CHECK_I(phy, WF_PHY_11N);
    CHECK_I(sec, WF_SECURITY_WPA2);

    CHECK_I(wf_scan_at(h, 2, ssid, sizeof(ssid), &sl, bssid, sizeof(bssid), &bl, &rssi,
                       &phy, &sec),
            0);
    CHECK(sl == 7 && memcmp(ssid, "Wpa2Net", 7) == 0);
    CHECK_I(rssi, -61);
    CHECK_I(phy, WF_PHY_11AC);
    CHECK_I(sec, WF_SECURITY_WPA2);

    CHECK_I(wf_scan_at(h, 3, ssid, sizeof(ssid), &sl, bssid, sizeof(bssid), &bl, &rssi,
                       &phy, &sec),
            0);
    CHECK_I(phy, WF_PHY_11G);
    CHECK_I(sec, WF_SECURITY_WPA);

    CHECK_I(wf_scan_at(h, 4, ssid, sizeof(ssid), &sl, bssid, sizeof(bssid), &bl, &rssi,
                       &phy, &sec),
            0);
    CHECK_I(rssi, -48);
    CHECK_I(phy, WF_PHY_11AX);
    CHECK_I(sec, WF_SECURITY_WPA3);

    CHECK_I(wf_scan_at(h, 5, ssid, sizeof(ssid), &sl, bssid, sizeof(bssid), &bl, &rssi,
                       &phy, &sec),
            0);
    CHECK_I(sec, WF_SECURITY_OWE);

    CHECK_I(wf_scan_at(h, 6, ssid, sizeof(ssid), &sl, bssid, sizeof(bssid), &bl, &rssi,
                       &phy, &sec),
            0);
    CHECK_I(sec, WF_SECURITY_WPA2_ENTERPRISE);

    CHECK_I(wf_scan_at(h, 7, ssid, sizeof(ssid), &sl, bssid, sizeof(bssid), &bl, &rssi,
                       &phy, &sec),
            0);
    CHECK_I(sec, WF_SECURITY_WPA3_ENTERPRISE);

    CHECK_I(wf_scan_at(h, 8, ssid, sizeof(ssid), &sl, bssid, sizeof(bssid), &bl, &rssi,
                       &phy, &sec),
            0);
    CHECK_I(sec, WF_SECURITY_WPA_ENTERPRISE);

    CHECK_I(wf_scan_at(h, 9, ssid, sizeof(ssid), &sl, bssid, sizeof(bssid), &bl, &rssi,
                       &phy, &sec),
            0);
    CHECK_I(sec, WF_SECURITY_WEP);

    CHECK_I(wf_scan_at(h, 10, ssid, sizeof(ssid), &sl, bssid, sizeof(bssid), &bl, &rssi,
                       &phy, &sec),
            0);
    CHECK(sl == sizeof(cafe) && memcmp(ssid, cafe, sizeof(cafe)) == 0);
    CHECK_I(rssi, -63);

    /* Too small SSID buffer: -2, scalars zero, buffer untouched. */
    uint8_t tiny[2];
    memset(tiny, 0xCC, sizeof(tiny));
    CHECK_I(wf_scan_at(h, 0, tiny, sizeof(tiny), &sl, bssid, sizeof(bssid), &bl, &rssi,
                       &phy, &sec),
            -2);
    CHECK_I(sl, 0);
    CHECK_I(bl, 0);
    CHECK_I(rssi, 0);
    CHECK_I(phy, 0);
    CHECK_I(sec, 0);
    CHECK(tiny[0] == 0xCC && tiny[1] == 0xCC);

    /* Too small BSSID buffer: success, bssid left untouched and len 0. */
    uint8_t tiny_bssid[4];
    memset(tiny_bssid, 0xEE, sizeof(tiny_bssid));
    CHECK_I(wf_scan_at(h, 0, ssid, sizeof(ssid), &sl, tiny_bssid, sizeof(tiny_bssid), &bl,
                       &rssi, &phy, &sec),
            0);
    CHECK_I(bl, 0);
    CHECK(tiny_bssid[0] == 0xEE && tiny_bssid[3] == 0xEE);
    CHECK_I(sl, 8);

    CHECK_I(wf_scan_at(h, 11, ssid, sizeof(ssid), &sl, bssid, sizeof(bssid), &bl, &rssi,
                       &phy, &sec),
            -1);
    CHECK_I(sl, 0);
    CHECK_I(wf_scan_poll(0), WF_SCAN_ERR_INVALID_HANDLE);
    CHECK_I(wf_scan_count(0), 0);
    CHECK_I(wf_scan_at(0, 0, ssid, sizeof(ssid), &sl, bssid, sizeof(bssid), &bl, &rssi,
                       &phy, &sec),
            -1);
    wf_scan_release(0);
    wf_scan_release(h);
}

static void test_scan_errors_power_and_timeout(void) {
    reset_all();
    /* No adapter. */
    fake_add_iface(0, wlan_interface_state_connected, 1, L"Unused");
    fake.iface_count = 0;
    uint64_t h = wf_scan_start();
    CHECK(h != 0);
    CHECK_I(wait_scan(h, 2000), WF_SCAN_ERR_NO_INTERFACE);
    wf_scan_release(h);

    /* WLAN service not active (as on Windows Server). */
    reset_all();
    fake.open_error = ERROR_SERVICE_NOT_ACTIVE;
    h = wf_scan_start();
    CHECK(h != 0);
    CHECK_I(wait_scan(h, 2000), WF_SCAN_ERR_NO_INTERFACE);
    CHECK_I(fake.scan_calls, 0);
    wf_scan_release(h);

    /* Radio off. */
    reset_all();
    fake_add_iface(0, wlan_interface_state_disconnected, 0, L"Radio Off");
    h = wf_scan_start();
    CHECK(h != 0);
    CHECK_I(wait_scan(h, 2000), WF_SCAN_ERR_POWER_OFF);
    CHECK_I(fake.scan_calls, 0);
    wf_scan_release(h);

    /* Scan failure notification. */
    reset_all();
    fake_add_iface(0, wlan_interface_state_disconnected, 1, L"Wi-Fi");
    fake.scan_mode = FAKE_SCAN_FAIL;
    h = wf_scan_start();
    CHECK(h != 0);
    CHECK_I(wait_scan(h, 2000), WF_SCAN_ERR_SCAN_FAILED);
    wf_scan_release(h);

    /* Scan call returns power invalid. */
    reset_all();
    fake_add_iface(0, wlan_interface_state_disconnected, 1, L"Wi-Fi");
    fake.scan_error = ERROR_NDIS_DOT11_POWER_STATE_INVALID;
    h = wf_scan_start();
    CHECK(h != 0);
    CHECK_I(wait_scan(h, 2000), WF_SCAN_ERR_POWER_OFF);
    wf_scan_release(h);

    /* Adapter removed during scan wait. */
    reset_all();
    fake_add_iface(0, wlan_interface_state_disconnected, 1, L"Wi-Fi");
    fake.scan_mode = FAKE_SCAN_REMOVE;
    h = wf_scan_start();
    CHECK(h != 0);
    CHECK_I(wait_scan(h, 2000), WF_SCAN_ERR_NO_INTERFACE);
    wf_scan_release(h);

    /* Scan timeout still reads the BSS list. */
    reset_all();
    wf_wifi_test_set_timeouts(80, 1000, 10, 1000);
    fake_add_iface(0, wlan_interface_state_connected, 1, L"Wi-Fi");
    fake.scan_mode = FAKE_SCAN_NONE;
    fake_add_bss_s("TimedOutNet", -57, dot11_phy_type_ht, 0);
    ULONGLONG started = GetTickCount64();
    h = wf_scan_start();
    CHECK(h != 0);
    CHECK_I(wait_scan(h, 2000), WF_SCAN_DONE);
    CHECK(GetTickCount64() - started >= 60);
    CHECK_I(wf_scan_count(h), 1);
    wf_scan_release(h);

    /* Access denied maps to the location state. */
    reset_all();
    fake_add_iface(0, wlan_interface_state_disconnected, 1, L"Wi-Fi");
    fake.scan_error = ERROR_ACCESS_DENIED;
    wf_location_init();
    h = wf_scan_start();
    CHECK(h != 0);
    CHECK_I(wait_scan(h, 2000), WF_SCAN_ERR_SCAN_FAILED);
    CHECK_I(wf_location_status(), WF_LOCATION_DENIED);
    wf_scan_release(h);
}

static void test_scan_start_is_async(void) {
    reset_all();
    fake_add_iface(0, wlan_interface_state_connected, 1, L"Wi-Fi");
    fake.scan_delay_ms = 250;
    fake_add_bss_s("SlowNet", -52, dot11_phy_type_ht, 0);
    ULONGLONG started = GetTickCount64();
    uint64_t h = wf_scan_start();
    ULONGLONG elapsed = GetTickCount64() - started;
    CHECK(h != 0);
    CHECK(elapsed < 150);
    CHECK_I(wf_scan_poll(h), WF_SCAN_PENDING);
    CHECK_I(wait_scan(h, 3000), WF_SCAN_DONE);
    CHECK_I(wf_scan_count(h), 1);
    wf_scan_release(h);
}

static void setup_connected_attrs(void) {
    fake.conn_connected = 1;
    memcpy(fake.conn_ssid, "OfficeNet", 9);
    fake.conn_ssid_len = 9;
    static const UCHAR mac[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
    memcpy(fake.conn_bssid, mac, 6);
    fake.conn_phy = dot11_phy_type_vht;
    memset(&fake.conn_sec, 0, sizeof(fake.conn_sec));
    fake.conn_sec.bSecurityEnabled = TRUE;
    fake.conn_sec.dot11AuthAlgorithm = DOT11_AUTH_ALGO_RSNA_PSK;
    fake.conn_sec.dot11CipherAlgorithm = DOT11_CIPHER_ALGO_CCMP;
    fake.conn_quality = 80;
    fake.rssi_error = ERROR_SUCCESS;
    fake.rssi_value = -47;
}

static void test_current_power_iface(void) {
    reset_all();
    fake_add_iface(0, wlan_interface_state_connected, 1, L"Caf\u00E9 Wi-Fi");
    setup_connected_attrs();

    CHECK_I(wf_wifi_power(), 1);

    uint8_t iface[WF_IFACE_CAP];
    int32_t n = wf_wifi_iface(iface, sizeof(iface));
    const char expect_iface[] = "Caf\xC3\xA9 Wi-Fi";
    CHECK_I(n, (int32_t)strlen(expect_iface));
    CHECK(n > 0 && memcmp(iface, expect_iface, (size_t)n) == 0);

    uint8_t small[4];
    memset(small, 0xAB, sizeof(small));
    CHECK_I(wf_wifi_iface(small, sizeof(small)), -2);
    CHECK(small[0] == 0xAB && small[3] == 0xAB);

    uint8_t ssid[WF_SSID_CAP];
    uint8_t bssid[WF_BSSID_CAP];
    uint64_t sl = 99, bl = 99;
    int32_t rssi = 99, phy = 99, sec = 99;
    CHECK_I(wf_wifi_current(ssid, sizeof(ssid), &sl, bssid, sizeof(bssid), &bl, &rssi,
                            &phy, &sec, 1),
            1);
    CHECK(sl == 9 && memcmp(ssid, "OfficeNet", 9) == 0);
    CHECK(bl == 17 && memcmp(bssid, "00:11:22:33:44:55", 17) == 0);
    CHECK_I(rssi, -47);
    CHECK_I(phy, WF_PHY_11AC);
    CHECK_I(sec, WF_SECURITY_WPA2);

    memset(bssid, 0x77, sizeof(bssid));
    memset(ssid, 0, sizeof(ssid));
    CHECK_I(wf_wifi_current(ssid, sizeof(ssid), &sl, bssid, sizeof(bssid), &bl, &rssi,
                            &phy, &sec, 0),
            1);
    CHECK(sl == 9 && memcmp(ssid, "OfficeNet", 9) == 0);
    CHECK_I(bl, 0);
    CHECK(bssid[0] == 0x77);
    CHECK_I(rssi, -47);
    CHECK_I(phy, 0);
    CHECK_I(sec, 0);

    /* SSID buffer too small. */
    uint8_t tiny[5];
    memset(tiny, 0xCD, sizeof(tiny));
    CHECK_I(wf_wifi_current(tiny, sizeof(tiny), &sl, bssid, sizeof(bssid), &bl, &rssi,
                            &phy, &sec, 1),
            -2);
    CHECK_I(sl, 0);
    CHECK_I(bl, 0);
    CHECK_I(rssi, 0);
    CHECK_I(phy, 0);
    CHECK_I(sec, 0);
    CHECK(tiny[0] == 0xCD && tiny[4] == 0xCD);

    /* BSSID buffer too small with details: SSID succeeds, BSSID left empty. */
    uint8_t tiny_bssid[8];
    memset(tiny_bssid, 0xEE, sizeof(tiny_bssid));
    CHECK_I(wf_wifi_current(ssid, sizeof(ssid), &sl, tiny_bssid, sizeof(tiny_bssid), &bl,
                            &rssi, &phy, &sec, 1),
            1);
    CHECK_I(bl, 0);
    CHECK(tiny_bssid[0] == 0xEE);
    CHECK_I(phy, WF_PHY_11AC);

    /* Live RSSI fallback from signal quality when opcode RSSI is unavailable. */
    fake.rssi_error = ERROR_NOT_SUPPORTED;
    fake.conn_quality = 100;
    CHECK_I(wf_wifi_current(ssid, sizeof(ssid), &sl, bssid, sizeof(bssid), &bl, &rssi,
                            &phy, &sec, 0),
            1);
    CHECK_I(rssi, -50);

    /* Redacted/invalid SSID. */
    fake.rssi_error = ERROR_SUCCESS;
    memcpy(fake.conn_ssid, "<redacted>", 10);
    fake.conn_ssid_len = 10;
    CHECK_I(wf_wifi_current(ssid, sizeof(ssid), &sl, bssid, sizeof(bssid), &bl, &rssi,
                            &phy, &sec, 0),
            0);
    uint8_t bad[] = {0xFF, 0xFE};
    memcpy(fake.conn_ssid, bad, 2);
    fake.conn_ssid_len = 2;
    CHECK_I(wf_wifi_current(ssid, sizeof(ssid), &sl, bssid, sizeof(bssid), &bl, &rssi,
                            &phy, &sec, 0),
            -2);

    /* Disconnected. */
    fake.conn_connected = 0;
    CHECK_I(wf_wifi_current(ssid, sizeof(ssid), &sl, bssid, sizeof(bssid), &bl, &rssi,
                            &phy, &sec, 1),
            0);

    /* Access denied is permission, not "no interface". */
    reset_all();
    fake_add_iface(0, wlan_interface_state_connected, 1, L"Wi-Fi");
    fake.conn_access_denied = 1;
    wf_location_init();
    CHECK_I(wf_wifi_current(ssid, sizeof(ssid), &sl, bssid, sizeof(bssid), &bl, &rssi,
                            &phy, &sec, 1),
            0);
    CHECK_I(wf_location_status(), WF_LOCATION_DENIED);

    /* Multiple adapters: active one wins; power on if any radio on. */
    reset_all();
    fake_add_iface(0, wlan_interface_state_disconnected, 0, L"Idle Radio Off");
    fake_add_iface(1, wlan_interface_state_connected, 1, L"Active Wi-Fi");
    setup_connected_attrs();
    CHECK_I(wf_wifi_power(), 1);
    n = wf_wifi_iface(iface, sizeof(iface));
    CHECK(n == 12 && memcmp(iface, "Active Wi-Fi", 12) == 0);
    CHECK_I(wf_wifi_current(ssid, sizeof(ssid), &sl, bssid, sizeof(bssid), &bl, &rssi,
                            &phy, &sec, 0),
            1);

    /* All radios off. */
    reset_all();
    fake_add_iface(0, wlan_interface_state_disconnected, 0, L"Off One");
    fake_add_iface(1, wlan_interface_state_disconnected, 0, L"Off Two");
    CHECK_I(wf_wifi_power(), 0);

    /* No adapter / service absent. */
    reset_all();
    CHECK_I(wf_wifi_power(), -1);
    CHECK_I(wf_wifi_iface(iface, sizeof(iface)), -1);
    CHECK_I(wf_wifi_current(ssid, sizeof(ssid), &sl, bssid, sizeof(bssid), &bl, &rssi,
                            &phy, &sec, 1),
            -1);
    reset_all();
    fake.open_error = ERROR_SERVICE_NOT_ACTIVE;
    CHECK_I(wf_wifi_power(), -1);
    CHECK_I(wf_wifi_iface(iface, sizeof(iface)), -1);
    CHECK_I(wf_wifi_current(ssid, sizeof(ssid), &sl, bssid, sizeof(bssid), &bl, &rssi,
                            &phy, &sec, 1),
            -1);
}

static void test_current_security_mapping(void) {
    struct {
        BOOL enabled;
        DOT11_AUTH_ALGORITHM auth;
        DOT11_CIPHER_ALGORITHM cipher;
        int32_t expected;
    } cases[] = {
        {FALSE, DOT11_AUTH_ALGO_80211_OPEN, DOT11_CIPHER_ALGO_NONE, WF_SECURITY_OPEN},
        {TRUE, DOT11_AUTH_ALGO_80211_SHARED_KEY, DOT11_CIPHER_ALGO_WEP, WF_SECURITY_WEP},
        {TRUE, DOT11_AUTH_ALGO_80211_OPEN, DOT11_CIPHER_ALGO_WEP, WF_SECURITY_WEP},
        {TRUE, DOT11_AUTH_ALGO_WPA_PSK, DOT11_CIPHER_ALGO_TKIP, WF_SECURITY_WPA},
        {TRUE, DOT11_AUTH_ALGO_WPA, DOT11_CIPHER_ALGO_TKIP, WF_SECURITY_WPA_ENTERPRISE},
        {TRUE, DOT11_AUTH_ALGO_RSNA_PSK, DOT11_CIPHER_ALGO_CCMP, WF_SECURITY_WPA2},
        {TRUE, DOT11_AUTH_ALGO_RSNA, DOT11_CIPHER_ALGO_CCMP, WF_SECURITY_WPA2_ENTERPRISE},
        {TRUE, (DOT11_AUTH_ALGORITHM)9, DOT11_CIPHER_ALGO_CCMP, WF_SECURITY_WPA3},
        {TRUE, (DOT11_AUTH_ALGORITHM)10, DOT11_CIPHER_ALGO_GCMP, WF_SECURITY_OWE},
        {TRUE, (DOT11_AUTH_ALGORITHM)11, DOT11_CIPHER_ALGO_GCMP_256,
         WF_SECURITY_WPA3_ENTERPRISE},
        {TRUE, (DOT11_AUTH_ALGORITHM)8, DOT11_CIPHER_ALGO_GCMP_256,
         WF_SECURITY_WPA3_ENTERPRISE},
        {TRUE, (DOT11_AUTH_ALGORITHM)99, DOT11_CIPHER_ALGO_CCMP, WF_SECURITY_UNKNOWN},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        reset_all();
        fake_add_iface(0, wlan_interface_state_connected, 1, L"Wi-Fi");
        setup_connected_attrs();
        fake.conn_sec.bSecurityEnabled = cases[i].enabled;
        fake.conn_sec.dot11AuthAlgorithm = cases[i].auth;
        fake.conn_sec.dot11CipherAlgorithm = cases[i].cipher;
        uint8_t ssid[WF_SSID_CAP], bssid[WF_BSSID_CAP];
        uint64_t sl = 0, bl = 0;
        int32_t rssi = 0, phy = 0, sec = 0;
        CHECK_I(wf_wifi_current(ssid, sizeof(ssid), &sl, bssid, sizeof(bssid), &bl, &rssi,
                                &phy, &sec, 1),
                1);
        CHECK_I(sec, cases[i].expected);
    }
}

static void test_location_consent_flow(void) {
    reset_all();
    fake_add_iface(0, wlan_interface_state_disconnected, 1, L"Wi-Fi");
    wf_wifi_test_set_timeouts(2000, 2000, 10, 0);
    CHECK_I(wf_location_status(), WF_LOCATION_UNKNOWN);
    fake.conn_access_denied = 1;
    wf_location_init();
    wf_location_request();
    CHECK_I(wait_location(WF_LOCATION_DENIED, 2000), WF_LOCATION_DENIED);
    /* The user grants consent in Settings; the next probe sees it. */
    fake.conn_access_denied = 0;
    fake.conn_connected = 0;
    CHECK_I(wait_location(WF_LOCATION_WHEN_IN_USE, 2000), WF_LOCATION_WHEN_IN_USE);

    /* Missing service and missing adapter are not "denied". */
    reset_all();
    fake.open_error = ERROR_SERVICE_NOT_ACTIVE;
    wf_location_init();
    wf_location_request();
    CHECK_I(wait_location(WF_LOCATION_WHEN_IN_USE, 2000), WF_LOCATION_WHEN_IN_USE);

    reset_all();
    wf_location_init();
    wf_location_request();
    CHECK_I(wait_location(WF_LOCATION_WHEN_IN_USE, 2000), WF_LOCATION_WHEN_IN_USE);

    /* Denied scan marks denied; a later allowed scan marks restored without
       waiting for the recheck interval. */
    reset_all();
    fake_add_iface(0, wlan_interface_state_disconnected, 1, L"Wi-Fi");
    wf_wifi_test_set_timeouts(200, 200, 10, 60000);
    fake.conn_access_denied = 1;
    wf_location_init();
    fake.scan_error = ERROR_ACCESS_DENIED;
    uint64_t h = wf_scan_start();
    CHECK(h != 0);
    CHECK_I(wait_scan(h, 2000), WF_SCAN_ERR_SCAN_FAILED);
    CHECK_I(wf_location_status(), WF_LOCATION_DENIED);
    wf_scan_release(h);

    fake.conn_access_denied = 0;
    fake.scan_error = ERROR_SUCCESS;
    fake.scan_mode = FAKE_SCAN_COMPLETE;
    fake_add_bss_s("AllowedNet", -55, dot11_phy_type_ht, 0);
    h = wf_scan_start();
    CHECK(h != 0);
    CHECK_I(wait_scan(h, 2000), WF_SCAN_DONE);
    CHECK_I(wf_location_status(), WF_LOCATION_WHEN_IN_USE);
    wf_scan_release(h);
}

static void test_location_probe_async_and_every_adapter(void) {
    /* The probe runs off the main thread and never blocks callers. */
    reset_all();
    fake_add_iface(0, wlan_interface_state_disconnected, 1, L"Wi-Fi A");
    fake.query_current_delay_ms = 150;
    wf_wifi_test_set_timeouts(2000, 2000, 10, 5000);
    wf_location_init();
    ULONGLONG started = GetTickCount64();
    wf_location_request();
    ULONGLONG elapsed = GetTickCount64() - started;
    CHECK(elapsed < 80);
    started = GetTickCount64();
    int32_t status = wf_location_status();
    elapsed = GetTickCount64() - started;
    CHECK(elapsed < 50);
    CHECK(status == WF_LOCATION_UNKNOWN || status == WF_LOCATION_WHEN_IN_USE);
    CHECK_I(wait_location(WF_LOCATION_WHEN_IN_USE, 2000), WF_LOCATION_WHEN_IN_USE);
    fake.query_current_delay_ms = 0;

    /* Denial on any adapter is detected; every adapter is queried. */
    reset_all();
    fake_add_iface(0, wlan_interface_state_disconnected, 1, L"Wi-Fi A");
    fake_add_iface(1, wlan_interface_state_disconnected, 1, L"Wi-Fi B");
    wf_wifi_test_set_timeouts(2000, 2000, 10, 5000);
    fake.conn_denied_mask = 1u << 1;
    wf_location_init();
    wf_location_request();
    CHECK_I(wait_location(WF_LOCATION_DENIED, 2000), WF_LOCATION_DENIED);
    CHECK_I(fake.current_queries, 2);

    /* Denial on the first adapter also queries the rest. */
    reset_all();
    fake_add_iface(0, wlan_interface_state_disconnected, 1, L"Wi-Fi A");
    fake_add_iface(1, wlan_interface_state_disconnected, 1, L"Wi-Fi B");
    wf_wifi_test_set_timeouts(2000, 2000, 10, 5000);
    fake.conn_denied_mask = 1u << 0;
    wf_location_init();
    wf_location_request();
    CHECK_I(wait_location(WF_LOCATION_DENIED, 2000), WF_LOCATION_DENIED);
    CHECK_I(fake.current_queries, 2);
}

static void test_location_revocation_throttle_and_settings(void) {
    /* Revocation while authorized and disconnected is noticed by the
       throttled background probe even though no scan/current call runs. */
    reset_all();
    fake_add_iface(0, wlan_interface_state_disconnected, 1, L"Wi-Fi");
    fake.conn_connected = 0;
    wf_wifi_test_set_timeouts(2000, 2000, 10, 60);
    wf_location_init();
    wf_location_request();
    CHECK_I(wait_location(WF_LOCATION_WHEN_IN_USE, 2000), WF_LOCATION_WHEN_IN_USE);
    LONG before = InterlockedCompareExchange(&fake.current_queries, 0, 0);
    fake.conn_access_denied = 1;
    CHECK_I(wait_location(WF_LOCATION_DENIED, 1500), WF_LOCATION_DENIED);
    CHECK(InterlockedCompareExchange(&fake.current_queries, 0, 0) > before);

    /* While denied with the default-ish interval, repeated status calls do
       not start a probe each time. */
    reset_all();
    fake_add_iface(0, wlan_interface_state_disconnected, 1, L"Wi-Fi");
    wf_wifi_test_set_timeouts(2000, 2000, 10, 5000);
    fake.conn_access_denied = 1;
    wf_location_init();
    wf_location_request();
    CHECK_I(wait_location(WF_LOCATION_DENIED, 2000), WF_LOCATION_DENIED);
    LONG probes = InterlockedCompareExchange(&fake.current_queries, 0, 0);
    for (int i = 0; i < 10; ++i) {
        CHECK_I(wf_location_status(), WF_LOCATION_DENIED);
    }
    Sleep(20);
    for (int i = 0; i < 10; ++i) {
        CHECK_I(wf_location_status(), WF_LOCATION_DENIED);
    }
    CHECK_I(fake.current_queries, probes);

    /* A short interval does re-probe while denied. */
    wf_wifi_test_set_timeouts(2000, 2000, 10, 60);
    Sleep(90);
    wf_location_status();
    CHECK(wait_counter_ge(&fake.current_queries, probes + 1, 1000));
    CHECK_I(wait_location(WF_LOCATION_DENIED, 1000), WF_LOCATION_DENIED);

    /* Opening Location settings makes the next status check probe sooner
       even with a long interval. */
    reset_all();
    fake_add_iface(0, wlan_interface_state_disconnected, 1, L"Wi-Fi");
    wf_wifi_test_set_timeouts(2000, 2000, 10, 60000);
    wf_location_init();
    wf_location_request();
    CHECK_I(wait_location(WF_LOCATION_WHEN_IN_USE, 2000), WF_LOCATION_WHEN_IN_USE);
    LONG before_settings = InterlockedCompareExchange(&fake.current_queries, 0, 0);
    fake.conn_access_denied = 1;
    Sleep(20);
    wf_location_status();
    CHECK_I(fake.current_queries, before_settings);
    wf_location_note_settings_opened();
    wf_location_status();
    CHECK_I(wait_location(WF_LOCATION_DENIED, 1500), WF_LOCATION_DENIED);
    CHECK(InterlockedCompareExchange(&fake.current_queries, 0, 0) > before_settings);
}

static void test_location_probe_generation_and_thread_failure(void) {
    uint64_t h;

    /* A delayed allowed probe must not overwrite a newer denied mark. */
    reset_all();
    fake_add_iface(0, wlan_interface_state_disconnected, 1, L"Wi-Fi");
    fake.query_current_delay_ms = 150;
    wf_wifi_test_set_timeouts(200, 200, 10, 60000);
    fake.conn_access_denied = 0;
    fake.scan_error = ERROR_ACCESS_DENIED;
    wf_location_init();
    wf_location_request();
    CHECK(wait_counter_ge(&fake.current_queries, 1, 1000));
    h = wf_scan_start();
    CHECK(h != 0);
    CHECK_I(wait_scan(h, 2000), WF_SCAN_ERR_SCAN_FAILED);
    CHECK_I(wf_location_status(), WF_LOCATION_DENIED);
    wf_scan_release(h);
    Sleep(300);
    CHECK_I(wf_location_status(), WF_LOCATION_DENIED);
    fake.query_current_delay_ms = 0;

    /* A delayed denied probe must not overwrite a newer allowed mark. */
    reset_all();
    fake_add_iface(0, wlan_interface_state_disconnected, 1, L"Wi-Fi");
    fake.query_current_delay_ms = 150;
    wf_wifi_test_set_timeouts(200, 200, 10, 60000);
    fake.conn_access_denied = 1;
    fake.scan_error = ERROR_SUCCESS;
    fake.scan_mode = FAKE_SCAN_COMPLETE;
    fake_add_bss_s("AllowedNet", -50, dot11_phy_type_ht, 0);
    wf_location_init();
    wf_location_request();
    CHECK(wait_counter_ge(&fake.current_queries, 1, 1000));
    fake.conn_access_denied = 0;
    h = wf_scan_start();
    CHECK(h != 0);
    CHECK_I(wait_scan(h, 2000), WF_SCAN_DONE);
    CHECK_I(wf_location_status(), WF_LOCATION_WHEN_IN_USE);
    wf_scan_release(h);
    Sleep(300);
    CHECK_I(wf_location_status(), WF_LOCATION_WHEN_IN_USE);
    fake.query_current_delay_ms = 0;

    /* A failed probe-thread creation keeps the request pending for retry. */
    reset_all();
    fake_add_iface(0, wlan_interface_state_disconnected, 1, L"Wi-Fi");
    wf_wifi_test_set_timeouts(200, 200, 10, 60000);
    wf_location_init();
    wf_location_request();
    CHECK_I(wait_location(WF_LOCATION_WHEN_IN_USE, 2000), WF_LOCATION_WHEN_IN_USE);
    LONG before = InterlockedCompareExchange(&fake.current_queries, 0, 0);
    fake.conn_access_denied = 1;
    wf_location_note_settings_opened();
    wf_wifi_test_fail_probe_thread(1);
    CHECK_I(wf_location_status(), WF_LOCATION_WHEN_IN_USE);
    CHECK_I(fake.current_queries, before);
    CHECK_I(wait_location(WF_LOCATION_DENIED, 1500), WF_LOCATION_DENIED);
    CHECK(InterlockedCompareExchange(&fake.current_queries, 0, 0) > before);
}

static void test_preferred_networks_and_profiles(void) {
    reset_all();
    fake_add_iface(0, wlan_interface_state_connected, 1, L"Wi-Fi A");
    fake_add_iface(1, wlan_interface_state_disconnected, 1, L"Wi-Fi B");

    wchar_t xml[FAKE_XML_CHARS];
    const uint8_t home[] = "HomeNet";
    make_profile_xml_hex(xml, FAKE_XML_CHARS, home, sizeof(home) - 1, 0);
    fake_add_profile(0, L"HomeProfile", xml, ERROR_SUCCESS);

    const uint8_t cafe[] = {'C', 'a', 'f', 0xC3, 0xA9};
    make_profile_xml_hex(xml, FAKE_XML_CHARS, cafe, sizeof(cafe), 0);
    fake_add_profile(0, L"Caf\u00E9 Profile", xml, ERROR_SUCCESS);

    make_profile_xml_name(xml, FAKE_XML_CHARS, L"Legacy &amp; Co");
    fake_add_profile(0, L"Legacy Profile", xml, ERROR_SUCCESS);

    const uint8_t bad[] = {0xFF, 0xFE};
    make_profile_xml_hex(xml, FAKE_XML_CHARS, bad, sizeof(bad), 0);
    fake_add_profile(0, L"BadUtf8", xml, ERROR_SUCCESS);

    const uint8_t redacted[] = "<redacted>";
    make_profile_xml_hex(xml, FAKE_XML_CHARS, redacted, sizeof(redacted) - 1, 0);
    fake_add_profile(0, L"Redacted", xml, ERROR_SUCCESS);

    make_profile_xml_name(xml, FAKE_XML_CHARS, L"");
    fake_add_profile(0, L"Empty", xml, ERROR_SUCCESS);

    make_profile_xml_hex(xml, FAKE_XML_CHARS, home, sizeof(home) - 1, 0);
    fake_add_profile(0, L"DeniedProfile", xml, ERROR_ACCESS_DENIED);

    /* Duplicate SSID on the second adapter is collapsed; another is kept. */
    make_profile_xml_hex(xml, FAKE_XML_CHARS, home, sizeof(home) - 1, 0);
    fake_add_profile(1, L"HomeOtherProfile", xml, ERROR_SUCCESS);
    const uint8_t other[] = "OtherNet";
    make_profile_xml_hex(xml, FAKE_XML_CHARS, other, sizeof(other) - 1, 0);
    fake_add_profile(1, L"Other Profile", xml, ERROR_SUCCESS);

    CHECK_I(wf_preferred_refresh(), 4);
    CHECK_I(wf_preferred_count(), 4);
    CHECK_I(fake.last_profile_get_input_flags, 0);
    CHECK(fake.profile_get_calls >= 7);

    uint8_t buf[WF_NAME_CAP];
    uint64_t len = 99;
    CHECK_I(wf_preferred_at(0, buf, sizeof(buf), &len), 0);
    CHECK(len == 7 && memcmp(buf, "HomeNet", 7) == 0);
    CHECK_I(wf_preferred_at(1, buf, sizeof(buf), &len), 0);
    CHECK(len == sizeof(cafe) && memcmp(buf, cafe, sizeof(cafe)) == 0);
    CHECK_I(wf_preferred_at(2, buf, sizeof(buf), &len), 0);
    CHECK(len == 11 && memcmp(buf, "Legacy & Co", 11) == 0);
    CHECK_I(wf_preferred_at(3, buf, sizeof(buf), &len), 0);
    CHECK(len == 8 && memcmp(buf, "OtherNet", 8) == 0);

    /* Too small: -1, full length reported, no copy. */
    uint8_t tiny[3];
    memset(tiny, 0xAA, sizeof(tiny));
    len = 0;
    CHECK_I(wf_preferred_at(0, tiny, sizeof(tiny), &len), -1);
    CHECK_I(len, 7);
    CHECK(tiny[0] == 0xAA && tiny[2] == 0xAA);
    len = 99;
    CHECK_I(wf_preferred_at(4, buf, sizeof(buf), &len), -1);
    CHECK_I(len, 0);
    len = 99;
    CHECK_I(wf_preferred_at(-1, buf, sizeof(buf), &len), -1);
    CHECK_I(len, 0);

    /* Failure clears the cache. */
    fake.iface_count = 0;
    CHECK(wf_preferred_refresh() < 0);
    CHECK_I(wf_preferred_count(), 0);
    len = 99;
    CHECK_I(wf_preferred_at(0, buf, sizeof(buf), &len), -1);
    CHECK_I(len, 0);

    /* Empty adapter/profile list is a successful empty result. */
    reset_all();
    fake_add_iface(0, wlan_interface_state_disconnected, 1, L"Wi-Fi");
    CHECK_I(wf_preferred_refresh(), 0);
    CHECK_I(wf_preferred_count(), 0);

    /* Service absent. */
    reset_all();
    fake.open_error = ERROR_SERVICE_NOT_ACTIVE;
    CHECK(wf_preferred_refresh() < 0);
    CHECK_I(wf_preferred_count(), 0);
}

static void test_profiles_multiple_ssids_and_name_length(void) {
    reset_all();
    fake_add_iface(0, wlan_interface_state_connected, 1, L"Wi-Fi");
    wchar_t xml[FAKE_XML_CHARS];
    const uint8_t one[] = "MultiOne";
    const uint8_t two[] = "MultiTwo";
    const uint8_t three[] = "MultiThree";
    make_profile_xml_multi(xml, FAKE_XML_CHARS, one, sizeof(one) - 1, two,
                           sizeof(two) - 1, three, sizeof(three) - 1);
    fake_add_profile(0, L"Multi Profile", xml, ERROR_SUCCESS);
    CHECK_I(wf_preferred_refresh(), 3);
    CHECK_I(wf_preferred_count(), 3);
    uint8_t buf[WF_NAME_CAP];
    uint64_t len = 0;
    CHECK_I(wf_preferred_at(0, buf, sizeof(buf), &len), 0);
    CHECK(len == sizeof(one) - 1 && memcmp(buf, one, len) == 0);
    CHECK_I(wf_preferred_at(1, buf, sizeof(buf), &len), 0);
    CHECK(len == sizeof(two) - 1 && memcmp(buf, two, len) == 0);
    CHECK_I(wf_preferred_at(2, buf, sizeof(buf), &len), 0);
    CHECK(len == sizeof(three) - 1 && memcmp(buf, three, len) == 0);

    /* Every SSID in every SSIDConfig can be joined through the same profile. */
    const uint8_t *targets[3] = {one, two, three};
    const size_t target_lens[3] = {sizeof(one) - 1, sizeof(two) - 1, sizeof(three) - 1};
    for (int i = 0; i < 3; ++i) {
        reset_all();
        wf_wifi_test_set_timeouts(500, 1500, 10, 1000);
        fake_add_iface(0, wlan_interface_state_disconnected, 1, L"Wi-Fi");
        make_profile_xml_multi(xml, FAKE_XML_CHARS, one, sizeof(one) - 1, two,
                               sizeof(two) - 1, three, sizeof(three) - 1);
        fake_add_profile(0, L"Multi Profile", xml, ERROR_SUCCESS);
        fake_add_bss(targets[i], target_lens[i], -50, dot11_phy_type_ht, 0);
        fake.scan_mode = FAKE_SCAN_COMPLETE;
        fake.connect_mode = FAKE_CONNECT_OK;
        uint64_t h = wf_join_start(targets[i], target_lens[i]);
        CHECK(h != 0);
        CHECK_I(wait_join(h, 3000), WF_JOIN_OK);
        CHECK(wcscmp(fake.last_connect_profile, L"Multi Profile") == 0);
        CHECK(fake.last_connect_ssid_len == target_lens[i] &&
              memcmp(fake.last_connect_ssid, targets[i], target_lens[i]) == 0);
        wf_join_release(h);
    }

    /* Name-only profiles are limited to 32 UTF-8 bytes (not 32 characters). */
    reset_all();
    fake_add_iface(0, wlan_interface_state_connected, 1, L"Wi-Fi");
    wchar_t long_name[32];
    for (int i = 0; i < 17; ++i) {
        long_name[i] = (wchar_t)0x00E9;
    }
    long_name[17] = L'\0';
    make_profile_xml_name(xml, FAKE_XML_CHARS, long_name);
    fake_add_profile(0, L"NameTooLong", xml, ERROR_SUCCESS);
    CHECK_I(wf_preferred_refresh(), 0);
    CHECK_I(wf_preferred_count(), 0);

    reset_all();
    fake_add_iface(0, wlan_interface_state_connected, 1, L"Wi-Fi");
    for (int i = 0; i < 16; ++i) {
        long_name[i] = (wchar_t)0x00E9;
    }
    long_name[16] = L'\0';
    make_profile_xml_name(xml, FAKE_XML_CHARS, long_name);
    fake_add_profile(0, L"NameExactly32", xml, ERROR_SUCCESS);
    CHECK_I(wf_preferred_refresh(), 1);
    CHECK_I(wf_preferred_at(0, buf, sizeof(buf), &len), 0);
    CHECK_I(len, 32);
    for (int i = 0; i < 16; ++i) {
        CHECK(buf[i * 2] == 0xC3 && buf[i * 2 + 1] == 0xA9);
    }
}

static void prepare_join_ok(const uint8_t *ssid, size_t len, int ibss) {
    reset_all();
    wf_wifi_test_set_timeouts(500, 1500, 10, 1000);
    fake_add_iface(0, wlan_interface_state_disconnected, 1, L"Wi-Fi");
    fake.scan_mode = FAKE_SCAN_COMPLETE;
    fake_add_bss(ssid, len, -50, dot11_phy_type_ht, 0);
    wchar_t xml[FAKE_XML_CHARS];
    make_profile_xml_hex(xml, FAKE_XML_CHARS, ssid, len, ibss);
    fake_add_profile(0, L"Saved Profile With Different Name", xml, ERROR_SUCCESS);
    fake.connect_mode = FAKE_CONNECT_OK;
}

static void test_join_profile_matching_success(void) {
    const uint8_t target[] = "TargetNet";
    prepare_join_ok(target, sizeof(target) - 1, 0);
    uint64_t h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK_I(wait_join(h, 3000), WF_JOIN_OK);
    CHECK_I(wf_join_detail(h), 0);
    CHECK_I(fake.connect_calls, 1);
    CHECK(wcscmp(fake.last_connect_profile, L"Saved Profile With Different Name") == 0);
    CHECK_I(fake.last_connect_mode, wlan_connection_mode_profile);
    CHECK_I(fake.last_connect_bss_type, dot11_BSS_type_infrastructure);
    CHECK(fake.last_connect_ssid_len == sizeof(target) - 1 &&
          memcmp(fake.last_connect_ssid, target, sizeof(target) - 1) == 0);
    CHECK(IsEqualGUID(&fake.last_connect_guid, &fake.ifaces[0].guid));
    CHECK(fake.scan_calls >= 1);
    CHECK_I(wf_join_detail(0), 0);
    wf_join_release(h);
    wf_join_release(0);

    /* IBSS profile uses dot11_BSS_type_independent. */
    prepare_join_ok(target, sizeof(target) - 1, 1);
    h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK_I(wait_join(h, 3000), WF_JOIN_OK);
    CHECK_I(fake.last_connect_bss_type, dot11_BSS_type_independent);
    wf_join_release(h);

    /* Already connected to the target: no WlanConnect needed. */
    reset_all();
    fake_add_iface(0, wlan_interface_state_connected, 1, L"Wi-Fi");
    setup_connected_attrs();
    memcpy(fake.conn_ssid, target, sizeof(target) - 1);
    fake.conn_ssid_len = sizeof(target) - 1;
    h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK_I(wait_join(h, 3000), WF_JOIN_OK);
    CHECK_I(fake.connect_calls, 0);
    wf_join_release(h);

    /* Join uses the same selection rule (connected adapter). */
    prepare_join_ok(target, sizeof(target) - 1, 0);
    reset_all();
    wf_wifi_test_set_timeouts(500, 1500, 10, 1000);
    fake_add_iface(0, wlan_interface_state_disconnected, 1, L"No Profile Here");
    fake_add_iface(1, wlan_interface_state_connected, 1, L"Has Profile");
    fake_add_bss(target, sizeof(target) - 1, -50, dot11_phy_type_ht, 0);
    wchar_t xml[FAKE_XML_CHARS];
    make_profile_xml_hex(xml, FAKE_XML_CHARS, target, sizeof(target) - 1, 0);
    fake_add_profile(1, L"Second Profile", xml, ERROR_SUCCESS);
    fake.connect_mode = FAKE_CONNECT_OK;
    h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK_I(wait_join(h, 3000), WF_JOIN_OK);
    CHECK(IsEqualGUID(&fake.last_connect_guid, &fake.ifaces[1].guid));
    wf_join_release(h);

    /* Late connection (polled until target is connected). */
    prepare_join_ok(target, sizeof(target) - 1, 0);
    fake.connect_mode = FAKE_CONNECT_LATE;
    fake.connect_late_polls = 3;
    h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK_I(wait_join(h, 3000), WF_JOIN_OK);
    CHECK(fake.query_calls >= 3);
    wf_join_release(h);

    /* Join does not block the caller while its scan runs. */
    prepare_join_ok(target, sizeof(target) - 1, 0);
    fake.scan_delay_ms = 250;
    ULONGLONG started = GetTickCount64();
    h = wf_join_start(target, sizeof(target) - 1);
    ULONGLONG elapsed = GetTickCount64() - started;
    CHECK(h != 0);
    CHECK(elapsed < 150);
    CHECK_I(wf_join_poll(h), WF_JOIN_PENDING);
    CHECK_I(wait_join(h, 3000), WF_JOIN_OK);
    wf_join_release(h);

    /* Duplicate SSIDs in the scan still produce one successful join. */
    prepare_join_ok(target, sizeof(target) - 1, 0);
    fake_add_bss(target, sizeof(target) - 1, -60, dot11_phy_type_ht, 0);
    fake_add_bss(target, sizeof(target) - 1, -45, dot11_phy_type_vht, 0);
    h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK_I(wait_join(h, 3000), WF_JOIN_OK);
    CHECK_I(fake.connect_calls, 1);
    wf_join_release(h);

    /* A hidden entry (empty SSID) is skipped, so the target is not present. */
    prepare_join_ok(target, sizeof(target) - 1, 0);
    fake.bss_count = 0;
    fake_add_bss(NULL, 0, -40, dot11_phy_type_ht, 0);
    h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK_I(wait_join(h, 3000), WF_JOIN_ERR_NOT_IN_SCAN);
    CHECK_I(fake.connect_calls, 0);
    wf_join_release(h);
}

static void test_join_falls_back_to_profile_owner(void) {
    const uint8_t target[] = "FallbackNet";
    uint64_t h;
    wchar_t xml[FAKE_XML_CHARS];
    uint8_t iface[WF_IFACE_CAP];
    uint8_t ssid[WF_SSID_CAP], bssid[WF_BSSID_CAP];
    uint64_t sl = 0, bl = 0;
    int32_t rssi = 0, phy = 0, sec = 0;

    reset_all();
    wf_wifi_test_set_timeouts(500, 1500, 10, 1000);
    fake_add_iface(0, wlan_interface_state_disconnected, 1, L"First Adapter");
    fake_add_iface(1, wlan_interface_state_disconnected, 1, L"Second Adapter");
    fake_add_bss(target, sizeof(target) - 1, -50, dot11_phy_type_ht, 0);
    make_profile_xml_hex(xml, FAKE_XML_CHARS, target, sizeof(target) - 1, 0);
    fake_add_profile(1, L"Second Only Profile", xml, ERROR_SUCCESS);
    fake.scan_mode = FAKE_SCAN_COMPLETE;
    fake.connect_mode = FAKE_CONNECT_OK;

    CHECK_I(wf_wifi_iface(iface, sizeof(iface)), 13);
    CHECK(memcmp(iface, "First Adapter", 13) == 0);

    h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK_I(wait_join(h, 3000), WF_JOIN_OK);
    CHECK_I(fake.connect_calls, 1);
    CHECK(IsEqualGUID(&fake.last_connect_guid, &fake.ifaces[1].guid));

    fake.last_current_guid = guid_for(99);
    CHECK_I(wf_wifi_current(ssid, sizeof(ssid), &sl, bssid, sizeof(bssid), &bl, &rssi, &phy,
                            &sec, 1),
            1);
    CHECK(sl == sizeof(target) - 1 && memcmp(ssid, target, sizeof(target) - 1) == 0);
    CHECK(IsEqualGUID(&fake.last_current_guid, &fake.ifaces[1].guid));
    CHECK_I(wf_wifi_iface(iface, sizeof(iface)), 14);
    CHECK(memcmp(iface, "Second Adapter", 14) == 0);
    wf_join_release(h);
}

static void test_join_failures_and_limits(void) {
    const uint8_t target[] = "TargetNet";

    /* start validation */
    reset_all();
    CHECK_I(wf_join_start(NULL, 5), 0);
    CHECK_I(wf_join_start(target, 0), 0);
    CHECK_I(wf_join_start(target, WF_SSID_CAP), 0);
    uint8_t bad_utf8[] = {0xFF, 0xFE};
    wf_wifi_test_set_timeouts(200, 500, 10, 1000);
    fake_add_iface(0, wlan_interface_state_disconnected, 1, L"Wi-Fi");
    uint64_t h = wf_join_start(bad_utf8, sizeof(bad_utf8));
    CHECK(h != 0);
    CHECK_I(wait_join(h, 2000), -1);
    wf_join_release(h);
    uint8_t long_ssid[33];
    memset(long_ssid, 'x', sizeof(long_ssid));
    h = wf_join_start(long_ssid, sizeof(long_ssid));
    CHECK(h != 0);
    CHECK_I(wait_join(h, 2000), -1);
    wf_join_release(h);
    CHECK_I(wf_join_poll(0), WF_JOIN_ERR_INVALID_HANDLE);

    /* Target not in scan results. */
    prepare_join_ok(target, sizeof(target) - 1, 0);
    fake.bss_count = 0;
    fake_add_bss_s("SomeOtherNet", -50, dot11_phy_type_ht, 0);
    h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK_I(wait_join(h, 3000), WF_JOIN_ERR_NOT_IN_SCAN);
    CHECK_I(fake.connect_calls, 0);
    wf_join_release(h);

    /* Profile missing. */
    prepare_join_ok(target, sizeof(target) - 1, 0);
    fake.profile_count = 0;
    h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK_I(wait_join(h, 3000), WF_JOIN_ERR_NOT_CONNECTED);
    CHECK_I(wf_join_detail(h), ERROR_NOT_FOUND);
    CHECK_I(fake.connect_calls, 0);
    wf_join_release(h);

    /* WlanConnect rejected. */
    prepare_join_ok(target, sizeof(target) - 1, 0);
    fake.connect_error = ERROR_ACCESS_DENIED;
    h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK_I(wait_join(h, 3000), WF_JOIN_ERR_REJECTED);
    CHECK_I(wf_join_detail(h), ERROR_ACCESS_DENIED);
    wf_join_release(h);

    /* WlanConnect reports power off. */
    prepare_join_ok(target, sizeof(target) - 1, 0);
    fake.connect_error = ERROR_NDIS_DOT11_POWER_STATE_INVALID;
    h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK_I(wait_join(h, 3000), WF_JOIN_ERR_POWER_OFF);
    CHECK_I(wf_join_detail(h), (int32_t)ERROR_NDIS_DOT11_POWER_STATE_INVALID);
    wf_join_release(h);

    /* Connection attempt failure notification. */
    prepare_join_ok(target, sizeof(target) - 1, 0);
    fake.connect_mode = FAKE_CONNECT_NOTIFY_FAIL;
    fake.connect_fail_reason = 229;
    h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK_I(wait_join(h, 3000), WF_JOIN_ERR_NOT_CONNECTED);
    CHECK_I(wf_join_detail(h), 229);
    wf_join_release(h);

    /* Join timeout: accepted but never connected. */
    prepare_join_ok(target, sizeof(target) - 1, 0);
    wf_wifi_test_set_timeouts(200, 120, 10, 1000);
    fake.connect_mode = FAKE_CONNECT_TIMEOUT;
    ULONGLONG started = GetTickCount64();
    h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK_I(wait_join(h, 3000), WF_JOIN_ERR_ACCEPTED_NO_CONNECT);
    ULONGLONG elapsed = GetTickCount64() - started;
    CHECK(elapsed >= 90 && elapsed < 2000);
    CHECK_I(wf_join_detail(h), 0);
    wf_join_release(h);

    /* Adapter removed during join wait. */
    prepare_join_ok(target, sizeof(target) - 1, 0);
    fake.connect_mode = FAKE_CONNECT_REMOVE;
    h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK_I(wait_join(h, 3000), WF_JOIN_ERR_NO_INTERFACE);
    wf_join_release(h);

    /* Adapter removed during the join's scan. */
    prepare_join_ok(target, sizeof(target) - 1, 0);
    fake.scan_mode = FAKE_SCAN_REMOVE;
    h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK_I(wait_join(h, 3000), WF_JOIN_ERR_NO_INTERFACE);
    CHECK_I(fake.connect_calls, 0);
    wf_join_release(h);

    /* Radio off, no adapter, service absent. */
    prepare_join_ok(target, sizeof(target) - 1, 0);
    fake.ifaces[0].radio = 0;
    h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK_I(wait_join(h, 3000), WF_JOIN_ERR_POWER_OFF);
    wf_join_release(h);

    reset_all();
    h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK_I(wait_join(h, 3000), WF_JOIN_ERR_NO_INTERFACE);
    wf_join_release(h);

    reset_all();
    fake.open_error = ERROR_SERVICE_NOT_ACTIVE;
    h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK_I(wait_join(h, 3000), WF_JOIN_ERR_NO_INTERFACE);
    wf_join_release(h);

    /* Scan access denied maps to rejected + location denied. */
    prepare_join_ok(target, sizeof(target) - 1, 0);
    fake.scan_error = ERROR_ACCESS_DENIED;
    wf_location_init();
    h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK_I(wait_join(h, 3000), WF_JOIN_ERR_REJECTED);
    CHECK_I(wf_join_detail(h), ERROR_ACCESS_DENIED);
    CHECK_I(wf_location_status(), WF_LOCATION_DENIED);
    wf_join_release(h);

    /* Early connected-query denial marks location denied even without a
       matching profile (no scan runs on that path). */
    reset_all();
    wf_wifi_test_set_timeouts(200, 500, 10, 60000);
    fake_add_iface(0, wlan_interface_state_connected, 1, L"Wi-Fi");
    setup_connected_attrs();
    fake.conn_access_denied = 1;
    fake.profile_count = 0;
    wf_location_init();
    h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK_I(wait_join(h, 3000), WF_JOIN_ERR_REJECTED);
    CHECK_I(wf_join_detail(h), ERROR_ACCESS_DENIED);
    CHECK_I(wf_location_status(), WF_LOCATION_DENIED);
    wf_join_release(h);
}

static void test_join_notifications_radio_and_link(void) {
    const uint8_t target[] = "TargetNet";
    const wchar_t profile[] = L"Saved Profile With Different Name";
    uint64_t h;

    /* A background auto-connect failure for another network is ignored. */
    prepare_join_ok(target, sizeof(target) - 1, 0);
    fake.connect_mode = FAKE_CONNECT_NOTIFY_OTHER_THEN_OK;
    h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK_I(wait_join(h, 3000), WF_JOIN_OK);
    CHECK_I(fake.connect_calls, 1);
    wf_join_release(h);

    /* Matching by SSID (even with another profile name) ends promptly. */
    prepare_join_ok(target, sizeof(target) - 1, 0);
    wf_wifi_test_set_timeouts(200, 2000, 10, 1000);
    fake.connect_mode = FAKE_CONNECT_NOTIFY_FAIL_SSID_ONLY;
    fake.connect_fail_reason = 229;
    ULONGLONG started = GetTickCount64();
    h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK_I(wait_join(h, 3000), WF_JOIN_ERR_NOT_CONNECTED);
    CHECK_I(wf_join_detail(h), 229);
    CHECK(GetTickCount64() - started < 500);
    wf_join_release(h);

    /* Matching by profile name when the event carries no SSID ends promptly. */
    prepare_join_ok(target, sizeof(target) - 1, 0);
    wf_wifi_test_set_timeouts(200, 2000, 10, 1000);
    fake.connect_mode = FAKE_CONNECT_NOTIFY_FAIL_PROFILE_ONLY;
    fake.connect_fail_reason = 228;
    started = GetTickCount64();
    h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK_I(wait_join(h, 3000), WF_JOIN_ERR_NOT_CONNECTED);
    CHECK_I(wf_join_detail(h), 228);
    CHECK(GetTickCount64() - started < 500);
    wf_join_release(h);

    /* Old-network disconnects are ignored in all three shapes. They arrive
     * after WlanConnect returned because fake_connect does not connect the
     * target at once, so a matcher that accepts them fails the join. */
    prepare_join_ok(target, sizeof(target) - 1, 0);
    fake.connect_mode = FAKE_CONNECT_OLD_DISCONNECT_DIFF_PROFILE;
    h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK_I(wait_join(h, 3000), WF_JOIN_OK);
    CHECK_I(fake.old_disconnect_notifications, 1);
    wf_join_release(h);

    prepare_join_ok(target, sizeof(target) - 1, 0);
    fake.connect_mode = FAKE_CONNECT_OLD_DISCONNECT_SAME_PROFILE;
    h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK_I(wait_join(h, 3000), WF_JOIN_OK);
    CHECK_I(fake.old_disconnect_notifications, 1);
    wf_join_release(h);

    prepare_join_ok(target, sizeof(target) - 1, 0);
    fake.connect_mode = FAKE_CONNECT_DISCONNECT_NO_IDS;
    h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK_I(wait_join(h, 3000), WF_JOIN_OK);
    CHECK_I(fake.old_disconnect_notifications, 1);
    wf_join_release(h);

    /* A disconnect event before the target connection starts is ignored; the
     * target connects on a later poll so observing the event first matters. */
    prepare_join_ok(target, sizeof(target) - 1, 0);
    fake.connect_mode = FAKE_CONNECT_DISCONNECT_BEFORE_START;
    h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK_I(wait_join(h, 3000), WF_JOIN_OK);
    CHECK_I(fake.old_disconnect_notifications, 1);
    wf_join_release(h);

    /* connection_complete with a failure reason ends promptly. */
    prepare_join_ok(target, sizeof(target) - 1, 0);
    wf_wifi_test_set_timeouts(200, 2000, 10, 1000);
    fake.connect_mode = FAKE_CONNECT_NOTIFY_COMPLETE_FAIL;
    fake.connect_fail_reason = 230;
    started = GetTickCount64();
    h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK_I(wait_join(h, 3000), WF_JOIN_ERR_NOT_CONNECTED);
    CHECK_I(wf_join_detail(h), 230);
    CHECK(GetTickCount64() - started < 500);
    wf_join_release(h);

    /* A matched link drop ends promptly instead of waiting for the timeout. */
    prepare_join_ok(target, sizeof(target) - 1, 0);
    wf_wifi_test_set_timeouts(200, 2000, 10, 1000);
    fake.connect_mode = FAKE_CONNECT_DISCONNECTED;
    fake.connect_fail_reason = 231;
    started = GetTickCount64();
    h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK_I(wait_join(h, 3000), WF_JOIN_ERR_NOT_CONNECTED);
    CHECK_I(wf_join_detail(h), 231);
    CHECK(GetTickCount64() - started < 500);
    wf_join_release(h);

    /* Radio switched off after WlanConnect was accepted reports -2 promptly. */
    prepare_join_ok(target, sizeof(target) - 1, 0);
    wf_wifi_test_set_timeouts(200, 1500, 20, 1000);
    fake.connect_mode = FAKE_CONNECT_RADIO_OFF;
    started = GetTickCount64();
    h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK_I(wait_join(h, 3000), WF_JOIN_ERR_POWER_OFF);
    CHECK_I(wf_join_detail(h), (int32_t)ERROR_NDIS_DOT11_POWER_STATE_INVALID);
    CHECK(GetTickCount64() - started < 800);
    wf_join_release(h);

    /* Connecting to another SSID is never reported as joined; it times out. */
    prepare_join_ok(target, sizeof(target) - 1, 0);
    wf_wifi_test_set_timeouts(200, 120, 10, 1000);
    fake.connect_mode = FAKE_CONNECT_OTHER_SSID;
    h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK_I(wait_join(h, 3000), WF_JOIN_ERR_ACCEPTED_NO_CONNECT);
    wf_join_release(h);

    /* Join failure notification delivered from a different thread. */
    prepare_join_ok(target, sizeof(target) - 1, 0);
    wf_wifi_test_set_timeouts(200, 2000, 50, 1000);
    fake.connect_mode = FAKE_CONNECT_TIMEOUT;
    h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK(wait_counter_ge(&fake.connect_calls, 1, 1000));
    AsyncNotifyCtx nctx;
    memset(&nctx, 0, sizeof(nctx));
    nctx.kind = 0;
    nctx.code = wlan_notification_acm_connection_attempt_fail;
    nctx.guid = fake.ifaces[0].guid;
    memcpy(nctx.ssid, target, sizeof(target) - 1);
    nctx.ssid_len = (uint32_t)(sizeof(target) - 1);
    copy_wstr(nctx.profile, 256, profile);
    nctx.reason = 229;
    nctx.delay_ms = 20;
    CHECK(run_async_notify(&nctx));
    started = GetTickCount64();
    CHECK_I(wait_join(h, 3000), WF_JOIN_ERR_NOT_CONNECTED);
    CHECK_I(wf_join_detail(h), 229);
    CHECK(GetTickCount64() - started < 800);
    wf_join_release(h);

    /* Scan completion notification delivered from a different thread. */
    reset_all();
    wf_wifi_test_set_timeouts(2000, 2000, 10, 5000);
    fake_add_iface(0, wlan_interface_state_connected, 1, L"Wi-Fi");
    fake.scan_mode = FAKE_SCAN_NONE;
    fake_add_bss_s("ThreadNet", -50, dot11_phy_type_ht, 0);
    h = wf_scan_start();
    CHECK(h != 0);
    CHECK(wait_counter_ge(&fake.scan_calls, 1, 1000));
    AsyncNotifyCtx sctx;
    memset(&sctx, 0, sizeof(sctx));
    sctx.kind = 1;
    sctx.code = wlan_notification_acm_scan_complete;
    sctx.guid = fake.last_scan_guid;
    sctx.delay_ms = 20;
    CHECK(run_async_notify(&sctx));
    CHECK_I(wait_scan(h, 3000), WF_SCAN_DONE);
    CHECK_I(wf_scan_count(h), 1);
    wf_scan_release(h);
}

static void test_duplicates_and_stress(void) {
    reset_all();
    fake_add_iface(0, wlan_interface_state_connected, 1, L"Wi-Fi");
    fake_add_bss_s("DupNet", -70, dot11_phy_type_ht, 0);
    fake_add_bss_s("DupNet", -45, dot11_phy_type_ht, 0);
    fake_add_bss_s("DupNet", -55, dot11_phy_type_ht, 0);
    for (int i = 0; i < 8; ++i) {
        uint64_t h = wf_scan_start();
        CHECK(h != 0);
        CHECK_I(wait_scan(h, 2000), WF_SCAN_DONE);
        CHECK_I(wf_scan_count(h), 3);
        wf_scan_release(h);
    }
}

static void test_adapter_selection_unified_and_sticky(void) {
    const uint8_t target[] = "SelectionNet";
    uint8_t iface[WF_IFACE_CAP];
    uint8_t ssid[WF_SSID_CAP], bssid[WF_BSSID_CAP];
    uint64_t sl = 0, bl = 0;
    int32_t rssi = 0, phy = 0, sec = 0;
    wchar_t xml[FAKE_XML_CHARS];

    /* Connected adapter B wins consistently in iface/current/scan/join. */
    reset_all();
    wf_wifi_test_set_timeouts(500, 1500, 10, 5000);
    fake_add_iface(0, wlan_interface_state_disconnected, 1, L"Adapter A");
    fake_add_iface(1, wlan_interface_state_connected, 1, L"Adapter B");
    setup_connected_attrs();
    CHECK_I(wf_wifi_iface(iface, sizeof(iface)), 9);
    CHECK(memcmp(iface, "Adapter B", 9) == 0);
    fake.last_current_guid = guid_for(99);
    CHECK_I(wf_wifi_current(ssid, sizeof(ssid), &sl, bssid, sizeof(bssid), &bl, &rssi, &phy,
                            &sec, 1),
            1);
    CHECK(IsEqualGUID(&fake.last_current_guid, &fake.ifaces[1].guid));
    fake.scan_mode = FAKE_SCAN_COMPLETE;
    fake_add_bss_s("SomeNet", -50, dot11_phy_type_ht, 0);
    uint64_t h = wf_scan_start();
    CHECK(h != 0);
    CHECK_I(wait_scan(h, 2000), WF_SCAN_DONE);
    CHECK(IsEqualGUID(&fake.last_scan_guid, &fake.ifaces[1].guid));
    wf_scan_release(h);
    fake_add_bss(target, sizeof(target) - 1, -50, dot11_phy_type_ht, 0);
    make_profile_xml_hex(xml, FAKE_XML_CHARS, target, sizeof(target) - 1, 0);
    fake_add_profile_guid(fake.ifaces[1].guid, L"B Profile", xml, ERROR_SUCCESS);
    fake.connect_mode = FAKE_CONNECT_OK;
    h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK_I(wait_join(h, 3000), WF_JOIN_OK);
    CHECK(IsEqualGUID(&fake.last_connect_guid, &fake.ifaces[1].guid));
    wf_join_release(h);

    /* Without a connected adapter the first choice is kept while usable,
       even when adapter enumeration order changes. */
    reset_all();
    wf_wifi_test_set_timeouts(500, 1500, 10, 5000);
    fake_add_iface(0, wlan_interface_state_disconnected, 1, L"Adapter A");
    fake_add_iface(1, wlan_interface_state_disconnected, 1, L"Adapter B");
    CHECK_I(wf_wifi_iface(iface, sizeof(iface)), 9);
    CHECK(memcmp(iface, "Adapter A", 9) == 0);
    GUID guid_a = fake.ifaces[0].guid;
    FakeIface tmp = fake.ifaces[0];
    fake.ifaces[0] = fake.ifaces[1];
    fake.ifaces[1] = tmp;
    CHECK_I(wf_wifi_iface(iface, sizeof(iface)), 9);
    CHECK(memcmp(iface, "Adapter A", 9) == 0);
    fake_add_bss(target, sizeof(target) - 1, -50, dot11_phy_type_ht, 0);
    fake.scan_mode = FAKE_SCAN_COMPLETE;
    h = wf_scan_start();
    CHECK(h != 0);
    CHECK_I(wait_scan(h, 2000), WF_SCAN_DONE);
    CHECK(IsEqualGUID(&fake.last_scan_guid, &guid_a));
    wf_scan_release(h);
    make_profile_xml_hex(xml, FAKE_XML_CHARS, target, sizeof(target) - 1, 0);
    fake_add_profile_guid(guid_a, L"A Profile", xml, ERROR_SUCCESS);
    fake.connect_mode = FAKE_CONNECT_OK;
    h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK_I(wait_join(h, 3000), WF_JOIN_OK);
    CHECK(IsEqualGUID(&fake.last_connect_guid, &guid_a));
    wf_join_release(h);

    /* A newly connected adapter beats the sticky choice. */
    fake.ifaces[1].state = wlan_interface_state_disconnected;
    fake.ifaces[0].state = wlan_interface_state_connected;
    CHECK_I(wf_wifi_iface(iface, sizeof(iface)), 9);
    CHECK(memcmp(iface, "Adapter B", 9) == 0);
}

static void test_wlan_error_paths(void) {
    uint8_t iface[WF_IFACE_CAP];
    uint8_t ssid[WF_SSID_CAP], bssid[WF_BSSID_CAP];
    uint64_t sl = 0, bl = 0;
    int32_t rssi = 0, phy = 0, sec = 0;
    uint64_t h;
    wchar_t xml[FAKE_XML_CHARS];
    const uint8_t target[] = "ErrorNet";

    /* enum_interfaces failure maps cleanly everywhere. */
    reset_all();
    fake_add_iface(0, wlan_interface_state_connected, 1, L"Wi-Fi");
    fake.enum_error = ERROR_GEN_FAILURE;
    CHECK_I(wf_wifi_power(), -1);
    CHECK_I(wf_wifi_iface(iface, sizeof(iface)), -1);
    CHECK_I(wf_wifi_current(ssid, sizeof(ssid), &sl, bssid, sizeof(bssid), &bl, &rssi, &phy,
                            &sec, 1),
            -1);
    CHECK(wf_preferred_refresh() < 0);
    CHECK_I(wf_preferred_count(), 0);
    h = wf_scan_start();
    CHECK(h != 0);
    CHECK_I(wait_scan(h, 2000), WF_SCAN_ERR_NO_INTERFACE);
    wf_scan_release(h);
    h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK_I(wait_join(h, 2000), WF_JOIN_ERR_NO_INTERFACE);
    wf_join_release(h);
    wf_location_init();
    wf_location_request();
    CHECK_I(wait_location(WF_LOCATION_WHEN_IN_USE, 2000), WF_LOCATION_WHEN_IN_USE);

    /* register_notification failure maps to scan/join failures and closes. */
    reset_all();
    wf_wifi_test_set_timeouts(300, 1000, 10, 1000);
    fake_add_iface(0, wlan_interface_state_disconnected, 1, L"Wi-Fi");
    fake.register_error = ERROR_GEN_FAILURE;
    fake.scan_mode = FAKE_SCAN_COMPLETE;
    h = wf_scan_start();
    CHECK(h != 0);
    CHECK_I(wait_scan(h, 2000), WF_SCAN_ERR_SCAN_FAILED);
    wf_scan_release(h);
    fake_add_bss(target, sizeof(target) - 1, -50, dot11_phy_type_ht, 0);
    make_profile_xml_hex(xml, FAKE_XML_CHARS, target, sizeof(target) - 1, 0);
    fake_add_profile(0, L"Reg Profile", xml, ERROR_SUCCESS);
    fake.connect_mode = FAKE_CONNECT_OK;
    h = wf_join_start(target, sizeof(target) - 1);
    CHECK(h != 0);
    CHECK_I(wait_join(h, 2000), WF_JOIN_ERR_NOT_CONNECTED);
    CHECK_I(wf_join_detail(h), ERROR_GEN_FAILURE);
    CHECK_I(fake.connect_calls, 0);
    wf_join_release(h);

    /* WlanGetNetworkBssList error mappings for scan and join. */
    struct {
        DWORD err;
        int32_t scan_code;
        int32_t join_code;
        int32_t join_detail;
    } cases[] = {
        {ERROR_ACCESS_DENIED, WF_SCAN_ERR_SCAN_FAILED, WF_JOIN_ERR_REJECTED,
         (int32_t)ERROR_ACCESS_DENIED},
        {ERROR_NDIS_DOT11_POWER_STATE_INVALID, WF_SCAN_ERR_POWER_OFF, WF_JOIN_ERR_POWER_OFF, 0},
        {ERROR_NOT_ENOUGH_MEMORY, WF_SCAN_ERR_NO_MEMORY, WF_JOIN_ERR_INVALID_HANDLE, 0},
        {ERROR_SERVICE_NOT_ACTIVE, WF_SCAN_ERR_NO_INTERFACE, WF_JOIN_ERR_NO_INTERFACE, 0},
        {ERROR_GEN_FAILURE, WF_SCAN_ERR_SCAN_FAILED, WF_JOIN_ERR_NOT_CONNECTED, 0},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        reset_all();
        wf_wifi_test_set_timeouts(300, 1000, 10, 60000);
        fake_add_iface(0, wlan_interface_state_disconnected, 1, L"Wi-Fi");
        fake.scan_mode = FAKE_SCAN_COMPLETE;
        fake.bss_error = cases[i].err;
        h = wf_scan_start();
        CHECK(h != 0);
        CHECK_I(wait_scan(h, 2000), cases[i].scan_code);
        wf_scan_release(h);

        fake_add_bss(target, sizeof(target) - 1, -50, dot11_phy_type_ht, 0);
        make_profile_xml_hex(xml, FAKE_XML_CHARS, target, sizeof(target) - 1, 0);
        fake_add_profile(0, L"Bss Error Profile", xml, ERROR_SUCCESS);
        fake.connect_mode = FAKE_CONNECT_OK;
        h = wf_join_start(target, sizeof(target) - 1);
        CHECK(h != 0);
        CHECK_I(wait_join(h, 2000), cases[i].join_code);
        CHECK_I(wf_join_detail(h), cases[i].join_detail);
        CHECK_I(fake.connect_calls, 0);
        wf_join_release(h);
    }

    /* An empty BSS list is a successful empty scan. */
    reset_all();
    wf_wifi_test_set_timeouts(300, 1000, 10, 1000);
    fake_add_iface(0, wlan_interface_state_disconnected, 1, L"Wi-Fi");
    fake.scan_mode = FAKE_SCAN_COMPLETE;
    fake.bss_count = 0;
    h = wf_scan_start();
    CHECK(h != 0);
    CHECK_I(wait_scan(h, 2000), WF_SCAN_DONE);
    CHECK_I(wf_scan_count(h), 0);
    wf_scan_release(h);
}

/* ------------------------------------------------------------------------- */
/* Real Windows tests (registry, mutex, logs, real WLAN API on the runner)     */
/* ------------------------------------------------------------------------- */

static int read_run_value(wchar_t *out, size_t out_chars, DWORD *type_out) {
    HKEY key = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0,
                      KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) {
        return 0;
    }
    DWORD type = 0, size = 0;
    LSTATUS st = RegQueryValueExW(key, L"Whyfy", NULL, &type, NULL, &size);
    if (st != ERROR_SUCCESS || size < sizeof(wchar_t) ||
        size > out_chars * sizeof(wchar_t) - sizeof(wchar_t)) {
        RegCloseKey(key);
        return 0;
    }
    wchar_t *buf = (wchar_t *)calloc(1, (size_t)size + sizeof(wchar_t));
    if (buf == NULL) {
        RegCloseKey(key);
        return 0;
    }
    st = RegQueryValueExW(key, L"Whyfy", NULL, &type, (LPBYTE)buf, &size);
    RegCloseKey(key);
    if (st != ERROR_SUCCESS) {
        free(buf);
        return 0;
    }
    copy_wstr(out, out_chars, buf);
    if (type_out != NULL) {
        *type_out = type;
    }
    free(buf);
    return 1;
}

static void restore_run_value(int had_value, const wchar_t *old_value, DWORD old_type) {
    HKEY key = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0,
                      KEY_SET_VALUE, &key) != ERROR_SUCCESS) {
        return;
    }
    if (had_value) {
        RegSetValueExW(key, L"Whyfy", 0, old_type, (const BYTE *)old_value,
                       (DWORD)((wcslen(old_value) + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(key, L"Whyfy");
    }
    RegCloseKey(key);
}

static void test_real_process_and_mutex(void) {
    CHECK_I(wf_process_id(), (int32_t)GetCurrentProcessId());
    CHECK_I(wf_single_instance(), 1);
    CHECK_I(wf_single_instance(), 1);

    wchar_t exe[32768];
    DWORD n = GetModuleFileNameW(NULL, exe, 32768);
    CHECK(n > 0 && n < 32768);
    if (n == 0 || n >= 32768) {
        return;
    }
    wchar_t cmd[32768 + 64];
    _snwprintf(cmd, sizeof(cmd) / sizeof(cmd[0]), L"\"%ls\" --single-instance-child", exe);
    cmd[(sizeof(cmd) / sizeof(cmd[0])) - 1] = L'\0';
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = (DWORD)sizeof(si);
    BOOL ok = CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si,
                             &pi);
    CHECK(ok != 0);
    if (ok) {
        DWORD wait = WaitForSingleObject(pi.hProcess, 10000);
        CHECK_I(wait, WAIT_OBJECT_0);
        DWORD code = 99;
        if (wait == WAIT_OBJECT_0) {
            GetExitCodeProcess(pi.hProcess, &code);
        }
        CHECK_I(code, 0);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}

static void test_real_login_item(void) {
    wchar_t old_value[4096];
    DWORD old_type = 0;
    int had = read_run_value(old_value, sizeof(old_value) / sizeof(old_value[0]), &old_type);

    CHECK_I(wf_login_item_set(0), 0);
    CHECK_I(wf_login_item_status(), WF_LOGIN_NOT_REGISTERED);
    CHECK_I(wf_login_item_set(1), 0);
    CHECK_I(wf_login_item_status(), WF_LOGIN_ENABLED);

    wchar_t value[4096];
    DWORD type = 0;
    CHECK(read_run_value(value, sizeof(value) / sizeof(value[0]), &type));
    CHECK_I(type, REG_SZ);
    wchar_t exe[32768];
    DWORD n = GetModuleFileNameW(NULL, exe, 32768);
    CHECK(n > 0 && n < 32768);
    wchar_t expected[32768 + 4];
    _snwprintf(expected, sizeof(expected) / sizeof(expected[0]), L"\"%ls\"", exe);
    expected[(sizeof(expected) / sizeof(expected[0])) - 1] = L'\0';
    if (wcscmp(value, expected) != 0) {
        printf("Run value mismatch: got [%ls] expected [%ls]\n", value, expected);
    }
    CHECK(wcscmp(value, expected) == 0);
    CHECK(wcslen(value) >= 2 && value[0] == L'"' && value[wcslen(value) - 1] == L'"');

    CHECK_I(wf_login_item_set(0), 0);
    CHECK_I(wf_login_item_status(), WF_LOGIN_NOT_REGISTERED);
    CHECK_I(wf_login_item_set(0), 0);
    CHECK_I(wf_login_item_status(), WF_LOGIN_NOT_REGISTERED);
    CHECK_I(wf_login_item_set(1), 0);
    CHECK_I(wf_login_item_set(0), 0);

    restore_run_value(had, old_value, old_type);
}

static wchar_t *wide_to_utf8_alloc(const wchar_t *wide, uint64_t *out_len) {
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, -1, NULL, 0, NULL, NULL);
    if (n <= 0) {
        return NULL;
    }
    char *utf8 = (char *)malloc((size_t)n);
    if (utf8 == NULL) {
        return NULL;
    }
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, -1, utf8, n, NULL, NULL);
    if (out_len != NULL) {
        *out_len = (uint64_t)(n - 1);
    }
    return (wchar_t *)utf8;
}

static uint8_t *read_file_bytes(const wchar_t *path, size_t *out_len) {
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) {
        return NULL;
    }
    LARGE_INTEGER size;
    if (!GetFileSizeEx(f, &size) || size.QuadPart < 0 || size.QuadPart > (LONGLONG)(1 << 20)) {
        CloseHandle(f);
        return NULL;
    }
    size_t len = (size_t)size.QuadPart;
    uint8_t *buf = (uint8_t *)malloc(len + 1);
    if (buf == NULL) {
        CloseHandle(f);
        return NULL;
    }
    DWORD read = 0;
    if (!ReadFile(f, buf, (DWORD)len, &read, NULL)) {
        free(buf);
        CloseHandle(f);
        return NULL;
    }
    CloseHandle(f);
    buf[read] = 0;
    *out_len = read;
    return buf;
}

static void delete_tree(const wchar_t *path) {
    wchar_t pattern[4096];
    _snwprintf(pattern, sizeof(pattern) / sizeof(pattern[0]), L"%ls\\*", path);
    pattern[(sizeof(pattern) / sizeof(pattern[0])) - 1] = L'\0';
    WIN32_FIND_DATAW fd;
    HANDLE find = FindFirstFileW(pattern, &fd);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) {
                continue;
            }
            wchar_t child[4096];
            _snwprintf(child, sizeof(child) / sizeof(child[0]), L"%ls\\%ls", path,
                       fd.cFileName);
            child[(sizeof(child) / sizeof(child[0])) - 1] = L'\0';
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                delete_tree(child);
            } else {
                DeleteFileW(child);
            }
        } while (FindNextFileW(find, &fd));
        FindClose(find);
    }
    RemoveDirectoryW(path);
}

static void test_real_logs_and_settings(void) {
    wchar_t temp[2048];
    DWORD n = GetTempPathW(2048, temp);
    CHECK(n > 0 && n < 2048);
    wchar_t dir[4096];
    _snwprintf(dir, sizeof(dir) / sizeof(dir[0]), L"%lsWhyfyNativeTest_%lu_caf\u00E9_\u6D4B\u8BD5",
               temp, (unsigned long)GetCurrentProcessId());
    dir[(sizeof(dir) / sizeof(dir[0])) - 1] = L'\0';
    delete_tree(dir);
    CreateDirectoryW(dir, NULL);

    wchar_t log_path[4096];
    _snwprintf(log_path, sizeof(log_path) / sizeof(log_path[0]),
               L"%ls\\logs\\nested\\whyfy.log", dir);
    log_path[(sizeof(log_path) / sizeof(log_path[0])) - 1] = L'\0';
    uint64_t path_len = 0;
    wchar_t *path_utf8_w = wide_to_utf8_alloc(log_path, &path_len);
    CHECK(path_utf8_w != NULL);
    const uint8_t *path_utf8 = (const uint8_t *)path_utf8_w;

    const uint8_t line1[] = {'h', 'e', 'l', 'l', 'o', ' ', 'c', 'a', 'f', 0xC3, 0xA9};
    const uint8_t line2[] = "second line \xE4\xB8\x96\xE7\x95\x8C";
    wf_log_append(path_utf8, path_len, line1, sizeof(line1) - 1);
    wf_log_append(path_utf8, path_len, line2, sizeof(line2) - 1);

    size_t content_len = 0;
    uint8_t *content = read_file_bytes(log_path, &content_len);
    CHECK(content != NULL);
    if (content != NULL) {
        /* Two lines, each "YYYY-MM-DD HH:mm:ss " + text + "\n". */
        CHECK(content_len == (20u + sizeof(line1) - 1 + 1u) +
                               (20u + sizeof(line2) - 1 + 1u));
        const uint8_t *p = content;
        for (int line = 0; line < 2; ++line) {
            CHECK(p[4] == '-' && p[7] == '-' && p[10] == ' ' && p[13] == ':' &&
                  p[16] == ':' && p[19] == ' ');
            for (int i = 0; i < 19; ++i) {
                if (i == 4 || i == 7 || i == 10 || i == 13 || i == 16) {
                    continue;
                }
                CHECK(p[i] >= '0' && p[i] <= '9');
            }
            p += 20;
            size_t want = line == 0 ? sizeof(line1) - 1 : sizeof(line2) - 1;
            const uint8_t *text = line == 0 ? line1 : line2;
            CHECK(memcmp(p, text, want) == 0);
            p += want;
            CHECK(*p == '\n');
            p += 1;
        }
        free(content);
    }

    /* Hostile inputs are swallowed. */
    wf_log_append(NULL, 0, line1, sizeof(line1) - 1);
    wf_log_append(path_utf8, 0, line1, sizeof(line1) - 1);
    const uint8_t nul_path[] = {'C', ':', '\\', 0, 'x'};
    wf_log_append(nul_path, sizeof(nul_path), line1, sizeof(line1) - 1);
    const uint8_t bad_path[] = {0xFF, 0xFE};
    wf_log_append(bad_path, sizeof(bad_path), line1, sizeof(line1) - 1);
    wf_log_append(path_utf8, path_len, NULL, 0);

    /* Opening an empty/invalid path fails cleanly. */
    CHECK_I(wf_open_logs(NULL, 0), -1);
    CHECK_I(wf_open_logs(path_utf8, 0), -1);
    CHECK_I(wf_open_logs(bad_path, sizeof(bad_path)), -1);

    wchar_t open_path[4096];
    _snwprintf(open_path, sizeof(open_path) / sizeof(open_path[0]),
               L"%ls\\open_me.log", dir);
    open_path[(sizeof(open_path) / sizeof(open_path[0])) - 1] = L'\0';
    uint64_t open_len = 0;
    wchar_t *open_utf8_w = wide_to_utf8_alloc(open_path, &open_len);
    CHECK(open_utf8_w != NULL);
    if (open_utf8_w != NULL) {
        CHECK_I(wf_open_logs((const uint8_t *)open_utf8_w, open_len), 0);
        CHECK(GetFileAttributesW(open_path) != INVALID_FILE_ATTRIBUTES);
    }
    free(open_utf8_w);
    free(path_utf8_w);

    CHECK_I(wf_open_location_settings(), 0);
    delete_tree(dir);
}

static int real_wlan_ops_matches(const WfWlanOps *t) {
    return t != NULL &&
           t->open_handle == WlanOpenHandle &&
           t->close_handle == WlanCloseHandle &&
           t->free_memory == WlanFreeMemory &&
           t->enum_interfaces == WlanEnumInterfaces &&
           t->query_interface == WlanQueryInterface &&
           t->scan == WlanScan &&
           t->get_network_bss_list == WlanGetNetworkBssList &&
           t->register_notification == WlanRegisterNotification &&
           t->get_profile_list == WlanGetProfileList &&
           t->get_profile == WlanGetProfile &&
           t->connect == WlanConnect;
}

static void test_real_wlan_ops_table(void) {
    const WfWlanOps *ops = wf_wifi_test_real_ops();
    CHECK(ops != NULL);
    if (ops == NULL) {
        return;
    }
    CHECK(ops->open_handle == WlanOpenHandle, "real WLAN ops open_handle is WlanOpenHandle");
    CHECK(ops->close_handle == WlanCloseHandle, "real WLAN ops close_handle is WlanCloseHandle");
    CHECK(ops->free_memory == WlanFreeMemory, "real WLAN ops free_memory is WlanFreeMemory");
    CHECK(ops->enum_interfaces == WlanEnumInterfaces,
          "real WLAN ops enum_interfaces is WlanEnumInterfaces");
    CHECK(ops->query_interface == WlanQueryInterface,
          "real WLAN ops query_interface is WlanQueryInterface");
    CHECK(ops->scan == WlanScan, "real WLAN ops scan is WlanScan");
    CHECK(ops->get_network_bss_list == WlanGetNetworkBssList,
          "real WLAN ops get_network_bss_list is WlanGetNetworkBssList");
    CHECK(ops->register_notification == WlanRegisterNotification,
          "real WLAN ops register_notification is WlanRegisterNotification");
    CHECK(ops->get_profile_list == WlanGetProfileList,
          "real WLAN ops get_profile_list is WlanGetProfileList");
    CHECK(ops->get_profile == WlanGetProfile, "real WLAN ops get_profile is WlanGetProfile");
    CHECK(ops->connect == WlanConnect, "real WLAN ops connect is WlanConnect");
    CHECK(real_wlan_ops_matches(ops), "the real WlanApi function table matches every WlanApi entry");

    WfWlanOps swapped = *ops;
    char saved[sizeof(swapped.open_handle)];
    memcpy(saved, &swapped.open_handle, sizeof(saved));
    memcpy(&swapped.open_handle, &swapped.close_handle, sizeof(swapped.open_handle));
    memcpy(&swapped.close_handle, saved, sizeof(swapped.close_handle));
    CHECK(!real_wlan_ops_matches(&swapped),
          "swapping two real WlanApi table entries fails the table check");
}

static void test_real_wlan_api_no_adapter(void) {
    /* The CI runner has no Wi-Fi: every real query reports unavailable or
       "no adapter/service" cleanly, never a crash or a permanent wait. */
    wf_wifi_test_set_ops(NULL);
    wf_wifi_test_reset_state();

    int32_t power = wf_wifi_power();
    CHECK(power == -1 || power == 0 || power == 1);
    uint8_t iface[WF_IFACE_CAP];
    int32_t iface_rc = wf_wifi_iface(iface, sizeof(iface));
    CHECK(iface_rc == -1 || iface_rc > 0);

    uint8_t ssid[WF_SSID_CAP], bssid[WF_BSSID_CAP];
    uint64_t sl = 1, bl = 1;
    int32_t rssi = 1, phy = 1, sec = 1;
    int32_t cur = wf_wifi_current(ssid, sizeof(ssid), &sl, bssid, sizeof(bssid), &bl, &rssi,
                                  &phy, &sec, 1);
    CHECK(cur == -1 || cur == 0);

    uint64_t h = wf_scan_start();
    CHECK(h != 0);
    int32_t st = wait_scan(h, 8000);
    if (st == WF_SCAN_DONE) {
        CHECK(wf_scan_count(h) >= 0);
    } else {
        CHECK_I(st, WF_SCAN_ERR_NO_INTERFACE);
    }
    wf_scan_release(h);

    h = wf_join_start((const uint8_t *)"NoSuchNetwork", 13);
    CHECK(h != 0);
    int32_t j = wait_join(h, 8000);
    if (j != WF_JOIN_ERR_NO_INTERFACE) {
        /* On a machine with Wi-Fi this might get further, but the runner must
           report no interface or a normal contract code, never hang/crash. */
        CHECK(j == WF_JOIN_ERR_NOT_IN_SCAN || j == WF_JOIN_ERR_NOT_CONNECTED ||
              j == WF_JOIN_ERR_REJECTED || j == WF_JOIN_ERR_POWER_OFF ||
              j == WF_JOIN_OK);
    }
    wf_join_release(h);

    int32_t pref = wf_preferred_refresh();
    if (pref < 0) {
        CHECK_I(wf_preferred_count(), 0);
    } else {
        CHECK_I(wf_preferred_count(), pref);
    }

    /* Location status stays a real state; no adapter/service must not be
       reported as denied consent. */
    wf_location_init();
    wf_location_request();
    int32_t loc = wait_location_known(5000);
    CHECK(loc == WF_LOCATION_WHEN_IN_USE || loc == WF_LOCATION_DENIED);
    printf("real WLAN on runner: power=%d iface=%d current=%d scan=%d join=%d preferred=%d location=%d\n",
           (int)power, (int)iface_rc, (int)cur, (int)st, (int)j, (int)pref, (int)loc);
    if (power == -1) {
        CHECK_I(loc, WF_LOCATION_WHEN_IN_USE);
        CHECK_I(cur, -1);
        CHECK_I(iface_rc, -1);
        if (st != WF_SCAN_DONE) {
            CHECK_I(st, WF_SCAN_ERR_NO_INTERFACE);
        }
        if (j != WF_JOIN_ERR_NO_INTERFACE) {
            CHECK(j == WF_JOIN_ERR_NOT_IN_SCAN || j == WF_JOIN_ERR_NOT_CONNECTED ||
                  j == WF_JOIN_ERR_REJECTED || j == WF_JOIN_ERR_POWER_OFF);
        }
        if (pref >= 0) {
            CHECK_I(pref, 0);
        }
    }
    wf_wifi_test_reset_state();
}

/* ------------------------------------------------------------------------- */
/* Entry point                                                                */
/* ------------------------------------------------------------------------- */

#define RUN_TEST(fn)                                                           \
    do {                                                                       \
        printf("test: %s\n", #fn);                                             \
        fn();                                                                  \
    } while (0)

#define RUN_FAKE_TEST(fn)                                                      \
    do {                                                                       \
        printf("test: %s\n", #fn);                                             \
        fn();                                                                  \
        check_fake_balanced(#fn);                                              \
    } while (0)

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc > 1 && strcmp(argv[1], "--single-instance-child") == 0) {
        return wf_single_instance() == 0 ? 0 : 2;
    }

    RUN_FAKE_TEST(test_scan_results_dbm_and_security);
    RUN_FAKE_TEST(test_scan_errors_power_and_timeout);
    RUN_FAKE_TEST(test_scan_start_is_async);
    RUN_FAKE_TEST(test_current_power_iface);
    RUN_FAKE_TEST(test_current_security_mapping);
    RUN_FAKE_TEST(test_location_consent_flow);
    RUN_FAKE_TEST(test_location_probe_async_and_every_adapter);
    RUN_FAKE_TEST(test_location_revocation_throttle_and_settings);
    RUN_FAKE_TEST(test_location_probe_generation_and_thread_failure);
    RUN_FAKE_TEST(test_preferred_networks_and_profiles);
    RUN_FAKE_TEST(test_profiles_multiple_ssids_and_name_length);
    RUN_FAKE_TEST(test_join_profile_matching_success);
    RUN_FAKE_TEST(test_join_falls_back_to_profile_owner);
    RUN_FAKE_TEST(test_join_failures_and_limits);
    RUN_FAKE_TEST(test_join_notifications_radio_and_link);
    RUN_FAKE_TEST(test_duplicates_and_stress);
    RUN_FAKE_TEST(test_adapter_selection_unified_and_sticky);
    RUN_FAKE_TEST(test_wlan_error_paths);

    /* Real Windows functions: keep these last. */
    RUN_TEST(test_real_process_and_mutex);
    RUN_TEST(test_real_login_item);
    RUN_TEST(test_real_logs_and_settings);
    RUN_TEST(test_real_wlan_ops_table);
    RUN_TEST(test_real_wlan_api_no_adapter);

    printf("windows native tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
