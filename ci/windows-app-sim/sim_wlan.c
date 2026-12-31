/*
 * Simulated WLAN function table and driver for the separate Windows app-loop
 * test build (ci/windows-app-sim). Never compiled into the shipped binary.
 *
 * It drives the real whyfy.app.run() Blood loop with the real Windows Wi-Fi,
 * system and UI backends, using a fake WLAN API table:
 *   1. start with Location denied (WLAN calls return ERROR_ACCESS_DENIED),
 *   2. grant Location and see the app recover without a restart,
 *   3. start connected to WeakNet (-75 dBm) while StrongNet (-45 dBm) is in
 *      range; after three confirming scans the app must join StrongNet,
 *   4. quit through the real popover Quit control.
 * The report clearly marks this as simulated.
 */
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include "wifi_internal.h"
#include "../whyfy.h"

#include <shellapi.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#ifndef NIN_SELECT
#define NIN_SELECT (WM_USER + 0)
#endif

#define SIM_WEAK_SSID "WeakNet"
#define SIM_WEAK_LEN 7u
#define SIM_STRONG_SSID "StrongNet"
#define SIM_STRONG_LEN 9u
#define SIM_WEAK_RSSI (-75)
#define SIM_STRONG_RSSI (-45)

/* ---- Fake WLAN state -------------------------------------------------- */

static GUID g_iface_guid;
static SRWLOCK g_cb_lock = SRWLOCK_INIT;
static WLAN_NOTIFICATION_CALLBACK g_cb = NULL;
static PVOID g_cb_ctx = NULL;

static volatile LONG g_denied = 1;
static volatile LONG g_connected_strong = 0;
static volatile LONG g_connect_calls = 0;
static volatile LONG g_scans_completed = 0;
static volatile LONG g_scans_at_join = -1;
static volatile LONG g_denied_queries = 0;

static void copy_wstr(wchar_t *dst, size_t cap, const wchar_t *src) {
    if (cap == 0) return;
    size_t i = 0;
    while (i + 1 < cap && src[i] != L'\0') {
        dst[i] = src[i];
        i++;
    }
    dst[i] = L'\0';
}

static void fire_notification(DWORD code, const GUID *guid, PVOID data, DWORD data_size) {
    WLAN_NOTIFICATION_CALLBACK cb = NULL;
    PVOID ctx = NULL;
    AcquireSRWLockShared(&g_cb_lock);
    cb = g_cb;
    ctx = g_cb_ctx;
    ReleaseSRWLockShared(&g_cb_lock);
    if (cb == NULL) return;
    WLAN_NOTIFICATION_DATA n;
    memset(&n, 0, sizeof(n));
    n.NotificationSource = WLAN_NOTIFICATION_SOURCE_ACM;
    n.NotificationCode = code;
    if (guid != NULL) n.InterfaceGuid = *guid;
    n.dwDataSize = data_size;
    n.pData = data;
    cb(&n, ctx);
}

static void fire_connection_notify(DWORD code, const GUID *guid, const uint8_t *ssid,
                                   size_t ssid_len, const wchar_t *profile, int32_t reason) {
    WLAN_CONNECTION_NOTIFICATION_DATA cn;
    memset(&cn, 0, sizeof(cn));
    if (profile != NULL) copy_wstr(cn.strProfileName, WLAN_MAX_NAME_LENGTH, profile);
    size_t len = ssid_len <= 32u ? ssid_len : 32u;
    if (ssid != NULL && len > 0) memcpy(cn.dot11Ssid.ucSSID, ssid, len);
    cn.dot11Ssid.uSSIDLength = (ULONG)len;
    cn.wlanReasonCode = (DWORD)reason;
    fire_notification(code, guid, &cn, (DWORD)sizeof(cn));
}

static void *sim_alloc(size_t size) {
    return calloc(1, size);
}

static DWORD WINAPI sim_open_handle(DWORD version, PVOID reserved, PDWORD negotiated,
                                    PHANDLE handle) {
    (void)version;
    (void)reserved;
    if (negotiated != NULL) *negotiated = 2;
    if (handle != NULL) *handle = (HANDLE)(uintptr_t)0x51A00001u;
    return ERROR_SUCCESS;
}

static DWORD WINAPI sim_close_handle(HANDLE handle, PVOID reserved) {
    (void)handle;
    (void)reserved;
    return ERROR_SUCCESS;
}

static VOID WINAPI sim_free_memory(PVOID memory) {
    if (memory != NULL) free(memory);
}

static DWORD WINAPI sim_enum_interfaces(HANDLE handle, PVOID reserved,
                                        PWLAN_INTERFACE_INFO_LIST *out) {
    (void)handle;
    (void)reserved;
    size_t size = offsetof(WLAN_INTERFACE_INFO_LIST, InterfaceInfo) +
                  sizeof(WLAN_INTERFACE_INFO);
    WLAN_INTERFACE_INFO_LIST *list = (WLAN_INTERFACE_INFO_LIST *)sim_alloc(size);
    if (list == NULL) return ERROR_NOT_ENOUGH_MEMORY;
    list->dwNumberOfItems = 1;
    list->dwIndex = 0;
    WLAN_INTERFACE_INFO *info = &list->InterfaceInfo[0];
    info->InterfaceGuid = g_iface_guid;
    copy_wstr(info->strInterfaceDescription, 256, L"Simulated Wi-Fi");
    info->isState = wlan_interface_state_connected;
    *out = list;
    return ERROR_SUCCESS;
}

static void fill_connected_attrs(WLAN_CONNECTION_ATTRIBUTES *attrs) {
    memset(attrs, 0, sizeof(*attrs));
    int strong = InterlockedCompareExchange(&g_connected_strong, 0, 0) != 0;
    const uint8_t *ssid = (const uint8_t *)(strong ? SIM_STRONG_SSID : SIM_WEAK_SSID);
    uint32_t len = strong ? SIM_STRONG_LEN : SIM_WEAK_LEN;
    attrs->isState = wlan_interface_state_connected;
    attrs->wlanConnectionMode = wlan_connection_mode_profile;
    copy_wstr(attrs->strProfileName, WLAN_MAX_NAME_LENGTH,
              strong ? L"StrongNet" : L"WeakNet");
    attrs->wlanAssociationAttributes.dot11Ssid.uSSIDLength = (ULONG)len;
    memcpy(attrs->wlanAssociationAttributes.dot11Ssid.ucSSID, ssid, len);
    attrs->wlanAssociationAttributes.dot11BssType = dot11_BSS_type_infrastructure;
    static const UCHAR bssid[6] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x01};
    memcpy(attrs->wlanAssociationAttributes.dot11Bssid, bssid, 6);
    attrs->wlanAssociationAttributes.dot11PhyType = (DOT11_PHY_TYPE)10; /* 802.11ax */
    attrs->wlanAssociationAttributes.wlanSignalQuality = strong ? 95u : 35u;
    attrs->wlanSecurityAttributes.bSecurityEnabled = TRUE;
    attrs->wlanSecurityAttributes.bOneXEnabled = FALSE;
    attrs->wlanSecurityAttributes.dot11AuthAlgorithm = DOT11_AUTH_ALGO_RSNA_PSK;
    attrs->wlanSecurityAttributes.dot11CipherAlgorithm = DOT11_CIPHER_ALGO_CCMP;
}

static DWORD WINAPI sim_query_interface(HANDLE handle, const GUID *guid,
                                        WLAN_INTF_OPCODE opcode, PVOID reserved,
                                        PDWORD size, PVOID *data,
                                        PWLAN_OPCODE_VALUE_TYPE value_type) {
    (void)handle;
    (void)reserved;
    (void)value_type;
    if (guid == NULL || !IsEqualGUID(guid, &g_iface_guid)) return ERROR_NOT_FOUND;
    if (opcode == wlan_intf_opcode_radio_state) {
        WLAN_RADIO_STATE *rs = (WLAN_RADIO_STATE *)sim_alloc(sizeof(WLAN_RADIO_STATE));
        if (rs == NULL) return ERROR_NOT_ENOUGH_MEMORY;
        rs->dwNumberOfPhys = 1;
        rs->PhyRadioState[0].dwPhyIndex = 0;
        rs->PhyRadioState[0].dot11SoftwareRadioState = dot11_radio_state_on;
        rs->PhyRadioState[0].dot11HardwareRadioState = dot11_radio_state_on;
        *size = (DWORD)sizeof(WLAN_RADIO_STATE);
        *data = rs;
        return ERROR_SUCCESS;
    }
    if (opcode == wlan_intf_opcode_current_connection) {
        if (InterlockedCompareExchange(&g_denied, 0, 0) != 0) {
            InterlockedIncrement(&g_denied_queries);
            *data = NULL;
            return ERROR_ACCESS_DENIED;
        }
        WLAN_CONNECTION_ATTRIBUTES *attrs =
            (WLAN_CONNECTION_ATTRIBUTES *)sim_alloc(sizeof(WLAN_CONNECTION_ATTRIBUTES));
        if (attrs == NULL) return ERROR_NOT_ENOUGH_MEMORY;
        fill_connected_attrs(attrs);
        *size = (DWORD)sizeof(*attrs);
        *data = attrs;
        return ERROR_SUCCESS;
    }
    if (opcode == wlan_intf_opcode_rssi) {
        LONG *value = (LONG *)sim_alloc(sizeof(LONG));
        if (value == NULL) return ERROR_NOT_ENOUGH_MEMORY;
        *value = InterlockedCompareExchange(&g_connected_strong, 0, 0) != 0
                     ? SIM_STRONG_RSSI
                     : SIM_WEAK_RSSI;
        *size = (DWORD)sizeof(LONG);
        *data = value;
        return ERROR_SUCCESS;
    }
    return ERROR_INVALID_PARAMETER;
}

static DWORD WINAPI sim_scan(HANDLE handle, const GUID *guid, PDOT11_SSID ssid,
                             PWLAN_RAW_DATA ie, PVOID reserved) {
    (void)handle;
    (void)ssid;
    (void)ie;
    (void)reserved;
    InterlockedIncrement(&g_scans_completed);
    fire_notification(wlan_notification_acm_scan_complete, guid, NULL, 0);
    return ERROR_SUCCESS;
}

static void fill_bss_entry(WLAN_BSS_ENTRY *e, const uint8_t *ssid, size_t len, LONG rssi,
                           UCHAR tag) {
    memset(e, 0, sizeof(*e));
    e->dot11Ssid.uSSIDLength = (ULONG)len;
    memcpy(e->dot11Ssid.ucSSID, ssid, len);
    e->dot11Bssid[0] = 0x02;
    e->dot11Bssid[4] = 0x00;
    e->dot11Bssid[5] = tag;
    e->lRssi = rssi;
    e->dot11BssPhyType = (DOT11_PHY_TYPE)10;
    e->usCapabilityInformation = 0x0001u; /* ESS, open */
}

static DWORD WINAPI sim_get_bss_list(HANDLE handle, const GUID *guid, PDOT11_SSID ssid,
                                     DOT11_BSS_TYPE bss_type, BOOL security,
                                     PVOID reserved, PWLAN_BSS_LIST *out) {
    (void)handle;
    (void)guid;
    (void)ssid;
    (void)bss_type;
    (void)security;
    (void)reserved;
    size_t header = offsetof(WLAN_BSS_LIST, wlanBssEntries);
    size_t total = header + 2u * sizeof(WLAN_BSS_ENTRY);
    WLAN_BSS_LIST *list = (WLAN_BSS_LIST *)sim_alloc(total);
    if (list == NULL) return ERROR_NOT_ENOUGH_MEMORY;
    list->dwTotalSize = (DWORD)total;
    list->dwNumberOfItems = 2;
    fill_bss_entry(&list->wlanBssEntries[0], (const uint8_t *)SIM_WEAK_SSID, SIM_WEAK_LEN,
                   SIM_WEAK_RSSI, 1);
    fill_bss_entry(&list->wlanBssEntries[1], (const uint8_t *)SIM_STRONG_SSID, SIM_STRONG_LEN,
                   SIM_STRONG_RSSI, 2);
    *out = list;
    return ERROR_SUCCESS;
}

static DWORD WINAPI sim_register_notification(HANDLE handle, DWORD source,
                                              BOOL ignore_duplicate,
                                              WLAN_NOTIFICATION_CALLBACK cb, PVOID ctx,
                                              PVOID reserved, PDWORD previous) {
    (void)handle;
    (void)ignore_duplicate;
    (void)reserved;
    (void)previous;
    AcquireSRWLockExclusive(&g_cb_lock);
    if (source == WLAN_NOTIFICATION_SOURCE_NONE) {
        g_cb = NULL;
        g_cb_ctx = NULL;
    } else if ((source & WLAN_NOTIFICATION_SOURCE_ACM) != 0) {
        g_cb = cb;
        g_cb_ctx = ctx;
    }
    ReleaseSRWLockExclusive(&g_cb_lock);
    return ERROR_SUCCESS;
}

static DWORD WINAPI sim_get_profile_list(HANDLE handle, const GUID *guid, PVOID reserved,
                                         PWLAN_PROFILE_INFO_LIST *out) {
    (void)handle;
    (void)guid;
    (void)reserved;
    size_t size = offsetof(WLAN_PROFILE_INFO_LIST, ProfileInfo) +
                  2u * sizeof(WLAN_PROFILE_INFO);
    WLAN_PROFILE_INFO_LIST *list = (WLAN_PROFILE_INFO_LIST *)sim_alloc(size);
    if (list == NULL) return ERROR_NOT_ENOUGH_MEMORY;
    list->dwNumberOfItems = 2;
    copy_wstr(list->ProfileInfo[0].strProfileName, WLAN_MAX_NAME_LENGTH, L"WeakNet");
    copy_wstr(list->ProfileInfo[1].strProfileName, WLAN_MAX_NAME_LENGTH, L"StrongNet");
    *out = list;
    return ERROR_SUCCESS;
}

static void ssid_hex(const uint8_t *ssid, size_t len, wchar_t *out, size_t cap) {
    static const wchar_t digits[] = L"0123456789abcdef";
    size_t p = 0;
    for (size_t i = 0; i < len && p + 2 < cap; ++i) {
        out[p++] = digits[(ssid[i] >> 4) & 0x0F];
        out[p++] = digits[ssid[i] & 0x0F];
    }
    if (cap > 0) out[p < cap ? p : cap - 1] = L'\0';
}

static DWORD WINAPI sim_get_profile(HANDLE handle, const GUID *guid, LPCWSTR name,
                                    PVOID reserved, LPWSTR *xml, DWORD *flags,
                                    DWORD *granted_access) {
    (void)handle;
    (void)guid;
    (void)reserved;
    (void)flags;
    (void)granted_access;
    if (name == NULL) return ERROR_NOT_FOUND;
    const uint8_t *ssid = NULL;
    size_t len = 0;
    if (CompareStringOrdinal(name, -1, L"WeakNet", -1, TRUE) == CSTR_EQUAL) {
        ssid = (const uint8_t *)SIM_WEAK_SSID;
        len = SIM_WEAK_LEN;
    } else if (CompareStringOrdinal(name, -1, L"StrongNet", -1, TRUE) == CSTR_EQUAL) {
        ssid = (const uint8_t *)SIM_STRONG_SSID;
        len = SIM_STRONG_LEN;
    } else {
        return ERROR_NOT_FOUND;
    }
    wchar_t hex[80];
    ssid_hex(ssid, len, hex, sizeof(hex) / sizeof(hex[0]));
    wchar_t xmlbuf[1024];
    _snwprintf(xmlbuf, sizeof(xmlbuf) / sizeof(xmlbuf[0]) - 1,
               L"<?xml version=\"1.0\"?><WLANProfile xmlns=\"http://www.microsoft.com/networking/WLAN/profile/v1\">"
               L"<name>%ls</name><SSIDConfig><SSID><hex>%ls</hex><name>ignored</name></SSID></SSIDConfig>"
               L"<MSM><connectionType>ESS</connectionType><security><sharedKey><keyMaterial>SIMULATED</keyMaterial></sharedKey></security></MSM></WLANProfile>",
               name, hex);
    xmlbuf[sizeof(xmlbuf) / sizeof(xmlbuf[0]) - 1] = L'\0';
    size_t chars = wcslen(xmlbuf);
    LPWSTR copy = (LPWSTR)sim_alloc((chars + 1) * sizeof(wchar_t));
    if (copy == NULL) return ERROR_NOT_ENOUGH_MEMORY;
    memcpy(copy, xmlbuf, (chars + 1) * sizeof(wchar_t));
    *xml = copy;
    return ERROR_SUCCESS;
}

static DWORD WINAPI sim_connect(HANDLE handle, const GUID *guid,
                                const PWLAN_CONNECTION_PARAMETERS params, PVOID reserved) {
    (void)handle;
    (void)reserved;
    InterlockedIncrement(&g_connect_calls);
    uint8_t ssid[32];
    uint32_t len = 0;
    if (params != NULL && params->pDot11Ssid != NULL) {
        len = params->pDot11Ssid->uSSIDLength;
        if (len > 32u) len = 32u;
        memcpy(ssid, params->pDot11Ssid->ucSSID, len);
    }
    int target_strong = len == SIM_STRONG_LEN &&
                        memcmp(ssid, SIM_STRONG_SSID, SIM_STRONG_LEN) == 0;
    InterlockedExchange(&g_scans_at_join,
                        InterlockedCompareExchange(&g_scans_completed, 0, 0));
    InterlockedExchange(&g_connected_strong, target_strong ? 1 : 0);
    wchar_t profile[64];
    copy_wstr(profile, 64, target_strong ? L"StrongNet" : L"WeakNet");
    fire_connection_notify(wlan_notification_acm_connection_complete,
                           guid != NULL ? guid : &g_iface_guid, ssid, len, profile, 0);
    return ERROR_SUCCESS;
}

static const WfWlanOps g_sim_ops = {
    sim_open_handle,
    sim_close_handle,
    sim_free_memory,
    sim_enum_interfaces,
    sim_query_interface,
    sim_scan,
    sim_get_bss_list,
    sim_register_notification,
    sim_get_profile_list,
    sim_get_profile,
    sim_connect,
};

/* ---- Test paths, report and controller -------------------------------- */

static wchar_t g_root[1024];
static wchar_t g_appdata[1200];
static wchar_t g_localappdata[1200];
static wchar_t g_status_path[1400];
static wchar_t g_log_path[1400];
static wchar_t g_report_path[1400];

static wchar_t g_last_status[4096];
static wchar_t g_last_log[16384];
static char g_last_status_u8[4096];
static char g_last_log_u8[16384];

static CRITICAL_SECTION g_report_lock;
static char g_report[65536];
static size_t g_report_len = 0;
static int g_checks = 0;
static int g_failures = 0;
static int g_config_ok = 0;
static int g_prepare_called = 0;
static int g_controller_started = 0;
static HANDLE g_controller_thread = NULL;
static volatile LONG g_app_done = 0;

static void join_path(wchar_t *dst, size_t cap, const wchar_t *dir, const wchar_t *leaf) {
    if (cap == 0) return;
    dst[0] = L'\0';
    size_t n = wcslen(dir);
    if (n >= cap) n = cap - 1;
    wmemcpy(dst, dir, n);
    dst[n] = L'\0';
    if (n + 1 < cap) {
        dst[n++] = L'\\';
        dst[n] = L'\0';
    }
    if (n < cap) wcsncat(dst, leaf, cap - wcslen(dst) - 1);
}

static void report_append(const char *text) {
    EnterCriticalSection(&g_report_lock);
    size_t len = strlen(text);
    if (g_report_len + len < sizeof(g_report)) {
        memcpy(g_report + g_report_len, text, len);
        g_report_len += len;
        g_report[g_report_len] = '\0';
    }
    LeaveCriticalSection(&g_report_lock);
}

static void sim_check(int cond, const char *fmt, ...) {
    char msg[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    char line[1200];
    snprintf(line, sizeof(line), "%s %s\n", cond ? "PASS" : "FAIL", msg);
    report_append(line);
    EnterCriticalSection(&g_report_lock);
    g_checks++;
    if (!cond) g_failures++;
    LeaveCriticalSection(&g_report_lock);
}

static int read_text_file(const wchar_t *path, wchar_t *wide_out, size_t wide_cap,
                          char *u8_out, size_t u8_cap) {
    HANDLE file = CreateFileW(path, GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return -1;
    LARGE_INTEGER sz;
    if (!GetFileSizeEx(file, &sz) || sz.QuadPart < 0) {
        CloseHandle(file);
        return -1;
    }
    char *buf = (char *)malloc((size_t)sz.QuadPart + 1);
    if (buf == NULL) {
        CloseHandle(file);
        return -1;
    }
    DWORD got = 0;
    size_t total = 0;
    while (total <= (size_t)sz.QuadPart) {
        DWORD chunk = (DWORD)((size_t)sz.QuadPart - total);
        if (chunk == 0) break;
        if (!ReadFile(file, buf + total, chunk, &got, NULL) || got == 0) break;
        total += got;
    }
    CloseHandle(file);
    buf[total] = '\0';
    size_t copy = total < u8_cap - 1 ? total : u8_cap - 1;
    memcpy(u8_out, buf, copy);
    u8_out[copy] = '\0';
    if (wide_out != NULL && wide_cap > 0) {
        int n = MultiByteToWideChar(CP_UTF8, 0, buf, (int)total, wide_out, (int)(wide_cap - 1));
        if (n < 0) n = 0;
        wide_out[n] = L'\0';
    }
    free(buf);
    return (int)total;
}

static int wait_file_contains(const wchar_t *path, wchar_t *wide_out, size_t wide_cap,
                              char *u8_out, size_t u8_cap, const char *needle, int timeout_ms) {
    ULONGLONG deadline = GetTickCount64() + (ULONGLONG)timeout_ms;
    for (;;) {
        int len = read_text_file(path, wide_out, wide_cap, u8_out, u8_cap);
        if (len >= 0 && strstr(u8_out, needle) != NULL) return 1;
        if (GetTickCount64() >= deadline) return 0;
        Sleep(20);
    }
}

static int wait_status_contains(const char *needle, int timeout_ms) {
    return wait_file_contains(g_status_path, g_last_status,
                              sizeof(g_last_status) / sizeof(g_last_status[0]),
                              g_last_status_u8, sizeof(g_last_status_u8), needle, timeout_ms);
}

static int wait_log_contains(const char *needle, int timeout_ms) {
    return wait_file_contains(g_log_path, g_last_log,
                              sizeof(g_last_log) / sizeof(g_last_log[0]),
                              g_last_log_u8, sizeof(g_last_log_u8), needle, timeout_ms);
}

static void write_report(void) {
    if (g_report_path[0] == L'\0') return;
    EnterCriticalSection(&g_report_lock);
    char final_buf[66560];
    int n = snprintf(final_buf, sizeof(final_buf),
                     "== Whyfy Windows simulated app-loop proof ==\n"
                     "NOTE: WLAN API calls were simulated; no real radio was used.\n"
                     "%sRESULT %s checks=%d failures=%d\n",
                     g_report, g_failures == 0 ? "PASS" : "FAIL", g_checks, g_failures);
    if (n < 0) n = 0;
    LeaveCriticalSection(&g_report_lock);
    HANDLE file = CreateFileW(g_report_path, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return;
    DWORD wrote = 0;
    WriteFile(file, final_buf, (DWORD)strlen(final_buf), &wrote, NULL);
    CloseHandle(file);
}

static void controller_abort(const char *why) {
    sim_check(0, "%s", why);
    write_report();
    ExitProcess(2);
}

static DWORD WINAPI sim_controller(LPVOID param) {
    (void)param;
    ULONGLONG started = GetTickCount64();

    /* 1. Location denied: permission state, no invented networks. */
    int ok = wait_status_contains("permission: denied", 15000);
    sim_check(ok, "simulated Location denied reaches the permission state");
    if (ok) {
        sim_check(strstr(g_last_status_u8, "not connected (location permission denied)") != NULL,
                  "denied status says not connected because of location permission");
        sim_check(strstr(g_last_status_u8, "ssid:") == NULL &&
                  strstr(g_last_status_u8, "interface:") == NULL,
                  "denied status names no SSID or interface");
    }
    sim_check(wait_log_contains("location access is denied", 2000),
              "denied Location is logged");
    sim_check(InterlockedCompareExchange(&g_denied_queries, 0, 0) > 0,
              "location probe saw ERROR_ACCESS_DENIED from the WLAN API");

    /* 2. Grant Location: the real loop recovers without a restart. */
    InterlockedExchange(&g_denied, 0);
    sim_check(wait_log_contains("location access granted", 10000),
              "granting Location logs recovery");
    sim_check(wait_status_contains("ssid: WeakNet", 10000),
              "weak network becomes current after Location is granted");
    sim_check(strstr(g_last_status_u8, "interface: Simulated Wi-Fi") != NULL,
              "status names the selected simulated interface");
    sim_check(wait_log_contains("connected to WeakNet", 2000),
              "connection to the weak network is logged");
    sim_check(wait_log_contains("loaded 2 saved networks", 2000),
              "both saved simulated profiles are loaded");

    /* 3. Stronger network for 3 scans then automatic switch. */
    ok = wait_log_contains("switching to StrongNet", 15000);
    sim_check(ok, "stronger network triggers an automatic switch");
    if (ok) {
        sim_check(strstr(g_last_log_u8, "3 confirmations") != NULL,
                  "switch log names 3 confirmations");
    }
    LONG scans_at_join = InterlockedCompareExchange(&g_scans_at_join, 0, 0);
    sim_check(scans_at_join >= 3,
              "join started only after 3 scans (scans before WlanConnect: %ld)",
              (long)scans_at_join);
    sim_check(wait_status_contains("ssid: StrongNet", 10000),
              "status shows StrongNet after the switch");
    sim_check(wait_log_contains("switched to StrongNet", 2000),
              "switch completion is logged");
    sim_check(strstr(g_last_status_u8, "rssi: -45 dBm") != NULL,
              "status shows the strong network's scan RSSI (-45 dBm)");
    sim_check(strstr(g_last_status_u8, "security: WPA2") != NULL,
              "status shows the strong network's WPA2 security");
    sim_check(strstr(g_last_status_u8, "phy mode: 802.11ax") != NULL,
              "status shows the strong network's 802.11ax PHY");
    Sleep(400);
    LONG connects = InterlockedCompareExchange(&g_connect_calls, 0, 0);
    sim_check(connects == 1, "exactly one join was issued (saw %ld)", (long)connects);
    sim_check(GetTickCount64() - started < 25000, "simulated scenario finished promptly");

    /* 4. Quit via the real popover's Quit control. */
    HWND hwnd = NULL;
    for (int i = 0; i < 100 && hwnd == NULL; i++) {
        hwnd = FindWindowW(L"WhyfyPopoverWindow", NULL);
        if (hwnd == NULL) Sleep(20);
    }
    sim_check(hwnd != NULL, "real popover window exists");
    if (hwnd == NULL) controller_abort("could not find the popover window to quit");
    PostMessageW(hwnd, WM_APP + 1, 0, MAKELPARAM(NIN_SELECT, 1));
    int visible = 0;
    for (int i = 0; i < 100; i++) {
        if (IsWindowVisible(hwnd)) {
            visible = 1;
            break;
        }
        Sleep(20);
    }
    sim_check(visible, "popover opens from its tray callback");
    if (!visible) controller_abort("popover did not open for quit");
    Sleep(100);
    PostMessageW(hwnd, WM_KEYDOWN, VK_END, 0);
    Sleep(50);
    PostMessageW(hwnd, WM_KEYDOWN, VK_RETURN, 0);
    ULONGLONG quit_deadline = GetTickCount64() + 8000;
    while (InterlockedCompareExchange(&g_app_done, 0, 0) == 0) {
        if (GetTickCount64() >= quit_deadline) {
            controller_abort("real app loop did not exit after Quit");
        }
        Sleep(20);
    }
    return 0;
}

/* ---- Exported entry points called by sim_main.blood -------------------- */

void wf_sim_prepare(void) {
    if (g_prepare_called) return;
    g_prepare_called = 1;
    InitializeCriticalSection(&g_report_lock);
    g_iface_guid.Data1 = 0x51A0F00Du;
    g_iface_guid.Data2 = 0x1000;
    g_iface_guid.Data3 = 0x2000;
    memset(g_iface_guid.Data4, 0, sizeof(g_iface_guid.Data4));
    g_iface_guid.Data4[7] = 1;

    DWORD n = GetEnvironmentVariableW(L"WF_SIM_ROOT", g_root,
                                      (DWORD)(sizeof(g_root) / sizeof(g_root[0])));
    if (n == 0 || n >= sizeof(g_root) / sizeof(g_root[0])) {
        wchar_t cwd[700];
        if (GetCurrentDirectoryW(700, cwd) == 0) wcscpy(cwd, L".");
        join_path(g_root, sizeof(g_root) / sizeof(g_root[0]), cwd, L"build\\win-sim-run");
    }
    wchar_t full[1200];
    if (GetFullPathNameW(g_root, 1200, full, NULL) != 0) {
        wcscpy(g_root, full);
    }
    join_path(g_appdata, sizeof(g_appdata) / sizeof(g_appdata[0]), g_root, L"appdata");
    join_path(g_localappdata, sizeof(g_localappdata) / sizeof(g_localappdata[0]), g_root,
              L"localappdata");
    CreateDirectoryW(g_root, NULL);
    CreateDirectoryW(g_appdata, NULL);
    CreateDirectoryW(g_localappdata, NULL);
    wchar_t path[1400];
    wchar_t logdir[1400];
    join_path(path, 1400, g_appdata, L"Whyfy");
    CreateDirectoryW(path, NULL);
    join_path(path, 1400, g_localappdata, L"Whyfy");
    CreateDirectoryW(path, NULL);
    join_path(g_status_path, 1400, path, L"status.txt");
    join_path(logdir, 1400, path, L"Logs");
    CreateDirectoryW(logdir, NULL);
    join_path(g_log_path, 1400, logdir, L"whyfy.log");
    join_path(g_report_path, 1400, g_root, L"report.txt");

    SetEnvironmentVariableW(L"APPDATA", g_appdata);
    SetEnvironmentVariableW(L"LOCALAPPDATA", g_localappdata);

    wchar_t cfg_path[1400];
    join_path(cfg_path, 1400, g_appdata, L"Whyfy\\config.json");
    static const char cfg_json[] =
        "{\n"
        "  \"scan_interval\": \"250ms\",\n"
        "  \"switch_threshold_dbm\": 10,\n"
        "  \"cooldown_period\": \"1m\",\n"
        "  \"whitelist\": [],\n"
        "  \"confirm_scans\": 3\n"
        "}\n";
    HANDLE cfg_file = CreateFileW(cfg_path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                                  FILE_ATTRIBUTE_NORMAL, NULL);
    if (cfg_file != INVALID_HANDLE_VALUE) {
        DWORD wrote = 0;
        g_config_ok = WriteFile(cfg_file, cfg_json, (DWORD)(sizeof(cfg_json) - 1), &wrote, NULL) &&
                      wrote == (DWORD)(sizeof(cfg_json) - 1);
        CloseHandle(cfg_file);
    }

    g_denied = 1;
    g_connected_strong = 0;
    g_connect_calls = 0;
    g_scans_completed = 0;
    g_scans_at_join = -1;
    g_denied_queries = 0;
    g_cb = NULL;
    g_cb_ctx = NULL;
    wf_wifi_test_reset_state();
    wf_wifi_test_set_ops(&g_sim_ops);
    wf_wifi_test_set_timeouts(1000, 1500, 20, 150);
}

void wf_sim_start(void) {
    g_controller_thread = CreateThread(NULL, 0, sim_controller, NULL, 0, NULL);
    if (g_controller_thread != NULL) {
        g_controller_started = 1;
    }
}

int wf_sim_finish(int rc) {
    InterlockedExchange(&g_app_done, 1);
    if (g_controller_started && g_controller_thread != NULL) {
        WaitForSingleObject(g_controller_thread, 10000);
        CloseHandle(g_controller_thread);
        g_controller_thread = NULL;
    }
    sim_check(g_config_ok, "simulation wrote an isolated fast-scan config");
    sim_check(g_controller_started, "simulation controller started");
    sim_check(rc == 0, "real app loop exited with code 0 (got %d)", rc);
    int len = read_text_file(g_log_path, g_last_log,
                             sizeof(g_last_log) / sizeof(g_last_log[0]),
                             g_last_log_u8, sizeof(g_last_log_u8));
    sim_check(len > 0, "log file was written");
    sim_check(strstr(g_last_log_u8, "whyfy starting") != NULL,
              "log has whyfy starting");
    sim_check(strstr(g_last_log_u8, "whyfy stopped") != NULL,
              "log has whyfy stopped after clean quit");
    sim_check(strstr(g_last_log_u8, "location access is denied") != NULL,
              "log keeps the denied Location line");
    sim_check(strstr(g_last_log_u8, "location access granted") != NULL,
              "log keeps the granted Location line");
    sim_check(GetFileAttributesW(g_status_path) == INVALID_FILE_ATTRIBUTES,
              "status file is removed on quit");
    write_report();
    return g_failures;
}
