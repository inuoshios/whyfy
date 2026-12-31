/*
 * Internal seam for the Windows Wi-Fi backend. Every WLAN API call goes
 * through this table so the logic can be exercised on machines without a
 * Wi-Fi adapter by installing fakes in tests. Not part of native/whyfy.h.
 */
#ifndef WHYFY_WINDOWS_WIFI_INTERNAL_H
#define WHYFY_WINDOWS_WIFI_INTERNAL_H

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <wlanapi.h>
#include <stdint.h>

typedef struct WfWlanOps {
    DWORD (WINAPI *open_handle)(DWORD dwClientVersion, PVOID pReserved,
                                PDWORD pdwNegotiatedVersion, PHANDLE phClientHandle);
    DWORD (WINAPI *close_handle)(HANDLE hClientHandle, PVOID pReserved);
    VOID (WINAPI *free_memory)(PVOID pMemory);
    DWORD (WINAPI *enum_interfaces)(HANDLE hClientHandle, PVOID pReserved,
                                    PWLAN_INTERFACE_INFO_LIST *ppInterfaceList);
    DWORD (WINAPI *query_interface)(HANDLE hClientHandle, const GUID *pInterfaceGuid,
                                    WLAN_INTF_OPCODE OpCode, PVOID pReserved,
                                    PDWORD pdwDataSize, PVOID *ppData,
                                    PWLAN_OPCODE_VALUE_TYPE pWlanOpcodeValueType);
    DWORD (WINAPI *scan)(HANDLE hClientHandle, const GUID *pInterfaceGuid,
                         PDOT11_SSID pDot11Ssid, PWLAN_RAW_DATA pIeData, PVOID pReserved);
    DWORD (WINAPI *get_network_bss_list)(HANDLE hClientHandle, const GUID *pInterfaceGuid,
                                         PDOT11_SSID pDot11Ssid, DOT11_BSS_TYPE dot11BssType,
                                         BOOL bSecurityEnabled, PVOID pReserved,
                                         PWLAN_BSS_LIST *ppWlanBssList);
    DWORD (WINAPI *register_notification)(HANDLE hClientHandle, DWORD dwNotifSource,
                                          BOOL bIgnoreDuplicate, WLAN_NOTIFICATION_CALLBACK funcCallback,
                                          PVOID pCallbackContext, PVOID pReserved,
                                          PDWORD pdwPrevNotifSource);
    DWORD (WINAPI *get_profile_list)(HANDLE hClientHandle, const GUID *pInterfaceGuid,
                                     PVOID pReserved, PWLAN_PROFILE_INFO_LIST *ppProfileList);
    DWORD (WINAPI *get_profile)(HANDLE hClientHandle, const GUID *pInterfaceGuid,
                                LPCWSTR strProfileName, PVOID pReserved,
                                LPWSTR *pstrProfileXml, DWORD *pdwFlags, DWORD *pdwGrantedAccess);
    DWORD (WINAPI *connect)(HANDLE hClientHandle, const GUID *pInterfaceGuid,
                            const PWLAN_CONNECTION_PARAMETERS pConnectionParameters,
                            PVOID pReserved);
} WfWlanOps;

/* Test hooks (not part of the Blood contract). Only compiled into test
 * builds (-DWF_WIFI_TEST) so the shipped binary has no simulated WLAN table
 * override or test seams. */
#ifdef WF_WIFI_TEST
void wf_wifi_test_set_ops(const WfWlanOps *ops);
void wf_wifi_test_set_timeouts(uint32_t scan_timeout_ms, uint32_t join_timeout_ms,
                               uint32_t join_poll_ms, uint32_t location_recheck_ms);
void wf_wifi_test_reset_state(void);
void wf_wifi_test_fail_probe_thread(int fail_next);
const WfWlanOps *wf_wifi_test_real_ops(void);
#endif

/* Called by wf_open_location_settings so the location probe runs sooner. */
void wf_location_note_settings_opened(void);

#endif /* WHYFY_WINDOWS_WIFI_INTERNAL_H */
