/* Unit tests for the pure NetworkManager parsing/conversion/mapping helpers.
 * Build with AddressSanitizer/UndefinedBehaviorSanitizer in CI. */
#include "../wifi_logic.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int g_failures = 0;

#define CHECK(cond)                                                                  \
    do {                                                                             \
        if (!(cond)) {                                                               \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
            g_failures++;                                                            \
        }                                                                            \
    } while (0)

static void test_strength_conversion(void) {
    CHECK(wf_nm_strength_to_dbm(0u) == -100);
    CHECK(wf_nm_strength_to_dbm(1u) == -99);
    CHECK(wf_nm_strength_to_dbm(50u) == -70);
    CHECK(wf_nm_strength_to_dbm(100u) == -40);
    CHECK(wf_nm_strength_to_dbm(101u) == -40);
    CHECK(wf_nm_strength_to_dbm(255u) == -40);
    int32_t previous = -1000;
    for (uint32_t s = 0; s <= 255u; s++) {
        int32_t dbm = wf_nm_strength_to_dbm((uint8_t)s);
        CHECK(dbm >= -100 && dbm <= -40);
        CHECK(dbm != 0);
        CHECK(dbm >= previous);
        previous = dbm;
    }
}

static void test_security_mapping(void) {
    const uint32_t privacy = WF_NM_AP_FLAG_PRIVACY;
    const uint32_t psk = WF_NM_AP_SEC_KEY_MGMT_PSK;
    const uint32_t one_x = WF_NM_AP_SEC_KEY_MGMT_802_1X;
    const uint32_t sae = WF_NM_AP_SEC_KEY_MGMT_SAE;
    const uint32_t owe = WF_NM_AP_SEC_KEY_MGMT_OWE;
    const uint32_t owe_tm = WF_NM_AP_SEC_KEY_MGMT_OWE_TM;
    const uint32_t suite_b = WF_NM_AP_SEC_KEY_MGMT_EAP_SUITE_B_192;
    const uint32_t tkip = WF_NM_AP_SEC_PAIR_TKIP | WF_NM_AP_SEC_GROUP_TKIP;
    const uint32_t ccmp = WF_NM_AP_SEC_PAIR_CCMP | WF_NM_AP_SEC_GROUP_CCMP;

    CHECK(wf_nm_security(0u, 0u, 0u) == WF_SECURITY_OPEN);
    CHECK(wf_nm_security(WF_NM_AP_FLAG_WPS | WF_NM_AP_FLAG_WPS_PBC, 0u, 0u) ==
          WF_SECURITY_OPEN);
    CHECK(wf_nm_security(privacy, 0u, 0u) == WF_SECURITY_WEP);
    CHECK(wf_nm_security(privacy, WF_NM_AP_SEC_PAIR_WEP40, 0u) == WF_SECURITY_WEP);
    CHECK(wf_nm_security(0u, WF_NM_AP_SEC_GROUP_WEP104, 0u) == WF_SECURITY_WEP);
    CHECK(wf_nm_security(privacy, psk | tkip, 0u) == WF_SECURITY_WPA);
    CHECK(wf_nm_security(privacy, tkip, 0u) == WF_SECURITY_WPA);
    CHECK(wf_nm_security(privacy, 0u, psk | ccmp) == WF_SECURITY_WPA2);
    CHECK(wf_nm_security(privacy, psk | tkip, psk | ccmp) == WF_SECURITY_WPA2);
    CHECK(wf_nm_security(privacy, one_x | tkip, 0u) == WF_SECURITY_WPA_ENTERPRISE);
    CHECK(wf_nm_security(privacy, 0u, one_x | ccmp) == WF_SECURITY_WPA2_ENTERPRISE);
    CHECK(wf_nm_security(privacy, 0u, sae | ccmp) == WF_SECURITY_WPA3);
    CHECK(wf_nm_security(privacy, 0u, suite_b | one_x) == WF_SECURITY_WPA3_ENTERPRISE);
    CHECK(wf_nm_security(privacy, 0u, owe) == WF_SECURITY_OWE);
    CHECK(wf_nm_security(privacy, 0u, owe_tm) == WF_SECURITY_OWE);
    CHECK(wf_nm_security(privacy, 0x10000000u, 0u) == WF_SECURITY_UNKNOWN);
    CHECK(wf_nm_security(0u, 0u, 0x10000000u) == WF_SECURITY_UNKNOWN);
    CHECK(wf_nm_security(0u, 0x10000000u, 0u) == WF_SECURITY_UNKNOWN);
}

static void test_phy_mapping(void) {
    CHECK(wf_nm_phy_mode(2412u, 11000u) == WF_PHY_11B);
    CHECK(wf_nm_phy_mode(2412u, 54000u) == WF_PHY_11G);
    CHECK(wf_nm_phy_mode(2437u, 300000u) == WF_PHY_11N);
    CHECK(wf_nm_phy_mode(2412u, 0u) == WF_PHY_UNKNOWN);
    CHECK(wf_nm_phy_mode(5180u, 54000u) == WF_PHY_11A);
    CHECK(wf_nm_phy_mode(5180u, 300000u) == WF_PHY_11N);
    CHECK(wf_nm_phy_mode(5180u, 866700u) == WF_PHY_11AC);
    CHECK(wf_nm_phy_mode(5180u, 0u) == WF_PHY_UNKNOWN);
    CHECK(wf_nm_phy_mode(5975u, 1200000u) == WF_PHY_11AX);
    CHECK(wf_nm_phy_mode(5955u, 0u) == WF_PHY_11AX);
    CHECK(wf_nm_phy_mode(0u, 0u) == WF_PHY_UNKNOWN);
    CHECK(wf_nm_phy_mode(5000u, 0u) == WF_PHY_UNKNOWN);
}

static void test_utf8(void) {
    CHECK(wf_utf8_valid((const uint8_t *)"hello", 5u));
    CHECK(wf_utf8_valid((const uint8_t *)"caf\xc3\xa9", 5u));
    CHECK(wf_utf8_valid((const uint8_t *)"\xe2\x82\xac", 3u));
    CHECK(wf_utf8_valid((const uint8_t *)"\xf0\x9f\x98\x80", 4u));
    CHECK(wf_utf8_valid((const uint8_t *)"\xf4\x8f\xbf\xbf", 4u));
    CHECK(wf_utf8_valid((const uint8_t *)"", 0u));

    CHECK(!wf_utf8_valid((const uint8_t *)"a\0b", 3u));
    CHECK(!wf_utf8_valid((const uint8_t *)"\xc0\x80", 2u));         /* overlong */
    CHECK(!wf_utf8_valid((const uint8_t *)"\xc1\xbf", 2u));         /* overlong */
    CHECK(!wf_utf8_valid((const uint8_t *)"\xe0\x80\x80", 3u));     /* overlong */
    CHECK(!wf_utf8_valid((const uint8_t *)"\xed\xa0\x80", 3u));     /* surrogate */
    CHECK(!wf_utf8_valid((const uint8_t *)"\xf0\x80\x80\x80", 4u)); /* overlong */
    CHECK(!wf_utf8_valid((const uint8_t *)"\xf4\x90\x80\x80", 4u)); /* > U+10FFFF */
    CHECK(!wf_utf8_valid((const uint8_t *)"\xf5\x80\x80\x80", 4u));
    CHECK(!wf_utf8_valid((const uint8_t *)"\x80", 1u));
    CHECK(!wf_utf8_valid((const uint8_t *)"\xc3", 1u));
    CHECK(!wf_utf8_valid((const uint8_t *)"\xe2\x82", 2u));
    CHECK(!wf_utf8_valid((const uint8_t *)"\xf0\x9f\x98", 3u));
    CHECK(!wf_utf8_valid((const uint8_t *)"\xfe", 1u));
    CHECK(!wf_utf8_valid((const uint8_t *)"\xff", 1u));
    CHECK(!wf_utf8_valid((const uint8_t *)"a\xc3\x28", 3u));
}

static void test_ssid_rules(void) {
    uint8_t max_ssid[WF_SSID_CAP];
    memset(max_ssid, 'a', sizeof(max_ssid));

    CHECK(!wf_ssid_is_usable(NULL, 0u));
    CHECK(!wf_ssid_is_usable(max_ssid, 0u));
    CHECK(wf_ssid_is_usable((const uint8_t *)"net", 3u));
    CHECK(wf_ssid_is_usable(max_ssid, WF_SSID_CAP - 1u));
    CHECK(!wf_ssid_is_usable(max_ssid, WF_SSID_CAP));
    CHECK(!wf_ssid_is_usable((const uint8_t *)"<redacted>", 10u));
    CHECK(wf_ssid_is_usable((const uint8_t *)"<redacted>x", 11u));
    CHECK(!wf_ssid_is_usable((const uint8_t *)"\xff\xfe", 2u));
    CHECK(!wf_ssid_is_usable((const uint8_t *)"a\0b", 3u));
    CHECK(wf_ssid_is_usable((const uint8_t *)"two words", 9u));
}

static void test_bssid_and_error_helpers(void) {
    CHECK(wf_bssid_text_valid("aa:bb:cc:dd:ee:ff", 17u));
    CHECK(wf_bssid_text_valid("AA:BB:CC:DD:EE:FF", 17u));
    CHECK(wf_bssid_text_valid("00:11:22:33:44:55", 17u));
    CHECK(!wf_bssid_text_valid(NULL, 17u));
    CHECK(!wf_bssid_text_valid("aa:bb:cc:dd:ee:ff", 16u));
    CHECK(!wf_bssid_text_valid("aa:bb:cc:dd:ee:fg", 17u));
    CHECK(!wf_bssid_text_valid("aa-bb-cc-dd-ee-ff", 17u));
    CHECK(!wf_bssid_text_valid("aa:bb:cc:dd:ee:", 17u));

    uint8_t bssid[6];
    CHECK(wf_parse_bssid_text("aa:bb:cc:dd:ee:ff", bssid));
    CHECK(bssid[0] == 0xaa && bssid[1] == 0xbb && bssid[2] == 0xcc &&
          bssid[3] == 0xdd && bssid[4] == 0xee && bssid[5] == 0xff);
    CHECK(wf_parse_bssid_text("00:11:22:33:44:55", bssid));
    CHECK(bssid[0] == 0x00 && bssid[1] == 0x11 && bssid[5] == 0x55);
    CHECK(!wf_parse_bssid_text("not-a-bssid", bssid));
    CHECK(!wf_parse_bssid_text("aa:bb:cc:dd:ee:fg", bssid));
    CHECK(!wf_parse_bssid_text(NULL, bssid));

    CHECK(wf_wifi_mode_is_client(NULL));
    CHECK(wf_wifi_mode_is_client(""));
    CHECK(wf_wifi_mode_is_client("infrastructure"));
    CHECK(!wf_wifi_mode_is_client("ap"));
    CHECK(!wf_wifi_mode_is_client("adhoc"));
    CHECK(!wf_wifi_mode_is_client("mesh"));

    CHECK(wf_error_is_permission("org.freedesktop.NetworkManager.PermissionDenied"));
    CHECK(wf_error_is_permission("org.freedesktop.DBus.Error.AccessDenied"));
    CHECK(wf_error_is_permission("org.freedesktop.NetworkManager.NotAuthorized"));
    CHECK(wf_error_is_permission("org.freedesktop.NetworkManager.Device.NotPrivileged"));
    CHECK(!wf_error_is_permission(NULL));
    CHECK(!wf_error_is_permission("org.freedesktop.NetworkManager.UnknownDevice"));
    CHECK(!wf_error_is_permission("org.freedesktop.DBus.Error.NoReply"));

    /* Rollback happens for every unsuccessful join unless the user acted or
     * another connection is already active. */
    CHECK(wf_rollback_allowed(WF_NM_DEVICE_STATE_DISCONNECTED, 0, 0, 0));
    CHECK(wf_rollback_allowed(WF_NM_DEVICE_STATE_FAILED, 0, 0, 0));
    CHECK(wf_rollback_allowed(WF_NM_DEVICE_STATE_CONFIG, 0, 0, 0));
    CHECK(wf_rollback_allowed(WF_NM_DEVICE_STATE_CONFIG, 1, 0, 0));
    CHECK(wf_rollback_allowed(0, 0, 0, 0));
    CHECK(!wf_rollback_allowed(WF_NM_DEVICE_STATE_DISCONNECTED, 0, 0, 1));
    CHECK(!wf_rollback_allowed(WF_NM_DEVICE_STATE_FAILED, 0, 0, 1));
    CHECK(!wf_rollback_allowed(WF_NM_DEVICE_STATE_CONFIG, 1, 0, 1));
    CHECK(!wf_rollback_allowed(WF_NM_DEVICE_STATE_ACTIVATED, 0, 0, 0));
    CHECK(!wf_rollback_allowed(WF_NM_DEVICE_STATE_ACTIVATED, 1, 0, 0));
    CHECK(!wf_rollback_allowed(WF_NM_DEVICE_STATE_DISCONNECTED, 0, 1, 0));
    CHECK(!wf_rollback_allowed(WF_NM_DEVICE_STATE_FAILED, 1, 1, 0));

    /* Only explicit user reasons stop rollback. */
    CHECK(!wf_rollback_reasons_allow(WF_NM_DEVICE_REASON_USER_REQUESTED, 1,
                                     WF_NM_ACTIVE_REASON_NONE, 1));
    CHECK(!wf_rollback_reasons_allow(0, 0, WF_NM_ACTIVE_REASON_USER_DISCONNECTED, 1));
    CHECK(!wf_rollback_reasons_allow(WF_NM_DEVICE_REASON_USER_REQUESTED, 1,
                                     WF_NM_ACTIVE_REASON_NO_SECRETS, 1));
    CHECK(!wf_rollback_reasons_allow(WF_NM_DEVICE_REASON_NO_SECRETS, 1,
                                     WF_NM_ACTIVE_REASON_USER_DISCONNECTED, 1));
    /* Known failures, unknown reasons and missing reasons all roll back. */
    CHECK(wf_rollback_reasons_allow(WF_NM_DEVICE_REASON_NO_SECRETS, 1, 0, 0));
    CHECK(wf_rollback_reasons_allow(WF_NM_DEVICE_REASON_SUPPLICANT_DISCONNECT, 1,
                                    WF_NM_ACTIVE_REASON_NONE, 1));
    CHECK(wf_rollback_reasons_allow(WF_NM_DEVICE_REASON_SUPPLICANT_CONFIG_FAILED, 1, 0, 0));
    CHECK(wf_rollback_reasons_allow(WF_NM_DEVICE_REASON_SUPPLICANT_FAILED, 1, 0, 0));
    CHECK(wf_rollback_reasons_allow(WF_NM_DEVICE_REASON_SUPPLICANT_TIMEOUT, 1, 0, 0));
    CHECK(wf_rollback_reasons_allow(WF_NM_DEVICE_REASON_SSID_NOT_FOUND, 1, 0, 0));
    CHECK(wf_rollback_reasons_allow(WF_NM_DEVICE_REASON_IP_CONFIG_UNAVAILABLE, 1,
                                    WF_NM_ACTIVE_REASON_DEVICE_DISCONNECTED, 1));
    CHECK(wf_rollback_reasons_allow(WF_NM_DEVICE_REASON_DHCP_START_FAILED, 1,
                                    WF_NM_ACTIVE_REASON_DEVICE_DISCONNECTED, 1));
    CHECK(wf_rollback_reasons_allow(WF_NM_DEVICE_REASON_DHCP_ERROR, 1,
                                    WF_NM_ACTIVE_REASON_DEVICE_DISCONNECTED, 1));
    CHECK(wf_rollback_reasons_allow(WF_NM_DEVICE_REASON_DHCP_FAILED, 1,
                                    WF_NM_ACTIVE_REASON_DEVICE_DISCONNECTED, 1));
    CHECK(wf_rollback_reasons_allow(WF_NM_DEVICE_REASON_CONFIG_FAILED, 1, 0, 0));
    CHECK(wf_rollback_reasons_allow(WF_NM_ACTIVE_REASON_DEVICE_DISCONNECTED,
                                    1, WF_NM_ACTIVE_REASON_DEVICE_DISCONNECTED, 1));
    CHECK(wf_rollback_reasons_allow(0, 0, 0, 0));
    CHECK(wf_rollback_reasons_allow(1, 1, WF_NM_ACTIVE_REASON_NONE, 1));
    CHECK(wf_rollback_reasons_allow(WF_NM_DEVICE_REASON_NEW_ACTIVATION, 1, 0, 0));
}

static void test_changing_refresh_delay(void) {
    CHECK(wf_snapshot_changing_delay_ms(0u) == 1000u);
    CHECK(wf_snapshot_changing_delay_ms(1u) == 2000u);
    CHECK(wf_snapshot_changing_delay_ms(2u) == 4000u);
    CHECK(wf_snapshot_changing_delay_ms(3u) == 8000u);
    CHECK(wf_snapshot_changing_delay_ms(4u) == 16000u);
    CHECK(wf_snapshot_changing_delay_ms(5u) == 20000u);
    CHECK(wf_snapshot_changing_delay_ms(6u) == 20000u);
    CHECK(wf_snapshot_changing_delay_ms(1000u) == 20000u);
}

static void test_device_selection(void) {
    CHECK(wf_choose_wifi_device(NULL, 0) == -1);

    /* Hostapd/unmanaged AP adapters can be listed before the station adapter. */
    WFDeviceChoice ap_then_client[] = {
        {WF_NM_WIFI_MODE_AP, 0, WF_NM_DEVICE_STATE_UNMANAGED},
        {WF_NM_WIFI_MODE_INFRA, 1, 30},
    };
    CHECK(wf_choose_wifi_device(ap_then_client, 2) == 1);

    /* An AP-mode adapter is not a client even if NetworkManager marks it active. */
    WFDeviceChoice ap_active[] = {
        {WF_NM_WIFI_MODE_AP, 1, WF_NM_DEVICE_STATE_ACTIVATED},
        {WF_NM_WIFI_MODE_INFRA, 1, 30},
    };
    CHECK(wf_choose_wifi_device(ap_active, 2) == 1);

    /* P2P/AP/mesh-only hardware or unmanaged-only adapters have no client. */
    WFDeviceChoice only_unmanaged[] = {{WF_NM_WIFI_MODE_INFRA, 1, WF_NM_DEVICE_STATE_UNMANAGED}};
    CHECK(wf_choose_wifi_device(only_unmanaged, 1) == -1);
    WFDeviceChoice only_not_managed[] = {{WF_NM_WIFI_MODE_INFRA, 0, WF_NM_DEVICE_STATE_ACTIVATED}};
    CHECK(wf_choose_wifi_device(only_not_managed, 1) == -1);
    WFDeviceChoice rejected_modes[] = {
        {WF_NM_WIFI_MODE_ADHOC, 1, WF_NM_DEVICE_STATE_ACTIVATED},
        {WF_NM_WIFI_MODE_AP, 1, WF_NM_DEVICE_STATE_ACTIVATED},
        {WF_NM_WIFI_MODE_MESH, 1, WF_NM_DEVICE_STATE_ACTIVATED},
    };
    CHECK(wf_choose_wifi_device(rejected_modes, 3) == -1);

    /* Unknown/unreadable mode is accepted for drivers that do not report it. */
    WFDeviceChoice unknown_mode[] = {
        {WF_NM_WIFI_MODE_ADHOC, 1, WF_NM_DEVICE_STATE_ACTIVATED},
        {-1, 1, 30},
        {WF_NM_WIFI_MODE_INFRA, 1, 30},
    };
    CHECK(wf_choose_wifi_device(unknown_mode, 3) == 1);

    /* Prefer the connected client over an earlier disconnected one. */
    WFDeviceChoice prefer_connected[] = {
        {WF_NM_WIFI_MODE_INFRA, 1, 30},
        {WF_NM_WIFI_MODE_INFRA, 1, WF_NM_DEVICE_STATE_ACTIVATED},
        {WF_NM_WIFI_MODE_INFRA, 1, WF_NM_DEVICE_STATE_ACTIVATED},
    };
    CHECK(wf_choose_wifi_device(prefer_connected, 3) == 1);

    /* While Wi-Fi is off, an unavailable client is still the client adapter. */
    WFDeviceChoice unavailable_client[] = {
        {WF_NM_WIFI_MODE_INFRA, 1, WF_NM_DEVICE_STATE_UNAVAILABLE},
        {WF_NM_WIFI_MODE_INFRA, 1, 30},
    };
    CHECK(wf_choose_wifi_device(unavailable_client, 2) == 0);

    CHECK(wf_device_state_is_changing(WF_NM_DEVICE_STATE_PREPARE));
    CHECK(wf_device_state_is_changing(WF_NM_DEVICE_STATE_CONFIG));
    CHECK(wf_device_state_is_changing(WF_NM_DEVICE_STATE_NEED_AUTH));
    CHECK(wf_device_state_is_changing(WF_NM_DEVICE_STATE_IP_CONFIG));
    CHECK(wf_device_state_is_changing(WF_NM_DEVICE_STATE_IP_CHECK));
    CHECK(wf_device_state_is_changing(WF_NM_DEVICE_STATE_SECONDARIES));
    CHECK(wf_device_state_is_changing(WF_NM_DEVICE_STATE_DEACTIVATING));
    CHECK(!wf_device_state_is_changing(WF_NM_DEVICE_STATE_DISCONNECTED));
    CHECK(!wf_device_state_is_changing(WF_NM_DEVICE_STATE_ACTIVATED));
    CHECK(!wf_device_state_is_changing(WF_NM_DEVICE_STATE_FAILED));
    CHECK(!wf_device_state_is_changing(WF_NM_DEVICE_STATE_UNAVAILABLE));
}

int main(void) {
    test_strength_conversion();
    test_security_mapping();
    test_phy_mapping();
    test_utf8();
    test_ssid_rules();
    test_bssid_and_error_helpers();
    test_changing_refresh_delay();
    test_device_selection();
    if (g_failures != 0) {
        fprintf(stderr, "%d test(s) failed\n", g_failures);
        return 1;
    }
    printf("wifi_logic: all tests passed\n");
    return 0;
}
