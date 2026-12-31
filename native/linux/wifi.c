/* Linux Wi-Fi backend for the wf_* contract in native/whyfy.h.
 *
 * Talks to NetworkManager over the system D-Bus (org.freedesktop.NetworkManager)
 * through libsystemd's sd-bus. No nmcli output is parsed and no shell is used.
 * Scan and join work run on background pthreads; the main thread only starts
 * jobs, polls their atomic state and reads finished records.
 *
 * Signal scale: NetworkManager exposes AccessPoint.Strength as 0..100 quality,
 * not dBm. Every reading (scan records and the connected network's live RSSI)
 * is converted with wf_nm_strength_to_dbm() in wifi_logic.h (-100..-40 dBm),
 * so one scan never mixes scales.
 *
 * Join contract on Linux:
 * - Only an already-saved NetworkManager connection whose 802-11-wireless
 *   "ssid" byte array equals the requested SSID bytes is activated. Connections
 *   are matched by SSID, never by profile name. No connection is created and no
 *   secret is supplied by Whyfy. NetworkManager's ActivateConnection has no
 *   non-interactive flag: on an authentication failure it requests new secrets
 *   from secret agents with ALLOW_INTERACTION, so a desktop secret agent may
 *   still show a password prompt even though Whyfy registers none.
 * - The target must be present in current scan results, otherwise -12.
 * - Success is reported only when the activated connection and its device are
 *   ACTIVATED and the device's ActiveAccessPoint SSID equals the target SSID.
 * - Failures map to the shared codes: -1 no interface/invalid SSID/NM missing,
 *   -2 Wi-Fi off (including turned off during the join), -12 target not in scan,
 *   -14 accepted but still activating at the deadline, -23 rejected by
 *   NetworkManager/polkit or no saved profile, -24 activation failed or
 *   deactivated, -100 invalid handle/internal error.
 * wf_join_detail carries a diagnostic code: a D-Bus/sd-bus error number or the
 * NetworkManager device failure reason, 0 when there is none.
 */
#define _GNU_SOURCE

#include "wifi_logic.h"

#include <systemd/sd-bus.h>

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define WF_NM_SERVICE "org.freedesktop.NetworkManager"
#define WF_NM_PATH "/org/freedesktop/NetworkManager"
#define WF_NM_IFACE "org.freedesktop.NetworkManager"
#define WF_NM_IFACE_DEVICE "org.freedesktop.NetworkManager.Device"
#define WF_NM_IFACE_WIRELESS "org.freedesktop.NetworkManager.Device.Wireless"
#define WF_NM_IFACE_AP "org.freedesktop.NetworkManager.AccessPoint"
#define WF_NM_IFACE_ACTIVE "org.freedesktop.NetworkManager.Connection.Active"
#define WF_NM_IFACE_SETTINGS "org.freedesktop.NetworkManager.Settings"
#define WF_NM_PATH_SETTINGS "/org/freedesktop/NetworkManager/Settings"
#define WF_NM_IFACE_SETTINGS_CONN "org.freedesktop.NetworkManager.Settings.Connection"

/* Worker jobs may wait for a busy/system bus; main-thread reads never do D-Bus
 * work directly, they read the background snapshot and only wait a bounded
 * time for an initial/requested refresh. */
#define WF_NM_WORKER_TIMEOUT_US 4000000ULL
#define WF_PATH_CAP 256u
#define WF_SNAPSHOT_FIRST_WAIT_MS 200ULL
#define WF_PREFERRED_WAIT_MS 150ULL
#define WF_SNAPSHOT_SAFETY_MS 20000ULL
#define WF_SNAPSHOT_STRENGTH_MS 4000ULL
#define WF_SNAPSHOT_RETRY_MS 1000ULL
#define WF_SNAPSHOT_STALE_MS 30000ULL

#define WF_SCAN_FRESH_MS 2000ULL
#define WF_SCAN_DEADLINE_MS 12000ULL
#define WF_JOIN_SCAN_WAIT_MS 9000ULL
#define WF_JOIN_TIMEOUT_MS 12000ULL
/* A rollback activation can stay ACTIVATING while the radio rescans and
 * associates; wait for it to connect, fail or be replaced, but never leave a
 * second activation request queued by starting another rollback. */
#define WF_ROLLBACK_TIMEOUT_MS 15000ULL
#define WF_LINUX_JOIN_ERR_INTERNAL (-100)

/* NetworkManager enums from nm-dbus-interface.h */
#define WF_NM_DEVICE_TYPE_WIFI 2u
#define WF_NM_ACTIVE_STATE_ACTIVATING 1u
#define WF_NM_ACTIVE_STATE_ACTIVATED 2u
#define WF_NM_ACTIVE_STATE_DEACTIVATING 3u
#define WF_NM_ACTIVE_STATE_DEACTIVATED 4u

/* ------------------------------------------------------------------------- */
/* Location: Linux has no CoreLocation gate for Wi-Fi names                   */
/* ------------------------------------------------------------------------- */

static _Atomic int g_location_initialized = 0;

static void wf_snapshot_ensure_started(void);

void wf_location_init(void) {
    atomic_store_explicit(&g_location_initialized, 1, memory_order_release);
    wf_snapshot_ensure_started();
}

void wf_location_request(void) {
    /* No OS location prompt on Linux; reading Wi-Fi names needs no permission. */
}

int32_t wf_location_status(void) {
    if (atomic_load_explicit(&g_location_initialized, memory_order_acquire) == 0) {
        return WF_LOCATION_UNKNOWN;
    }
    return WF_LOCATION_WHEN_IN_USE;
}

/* ------------------------------------------------------------------------- */
/* sd-bus helpers and per-refresh deadline                                    */
/* ------------------------------------------------------------------------- */

static uint64_t wf_now_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) {
        return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
    }
    return (uint64_t)time(NULL) * 1000u;
}

static int wf_boottime_ms64(int64_t *out) {
    struct timespec ts;
#ifdef CLOCK_BOOTTIME
    if (clock_gettime(CLOCK_BOOTTIME, &ts) != 0) {
        return -1;
    }
#else
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return -1;
    }
#endif
    *out = (int64_t)ts.tv_sec * 1000 + (int64_t)ts.tv_nsec / 1000000;
    return 0;
}

/* Non-zero only on the snapshot refresh thread while a refresh is in flight. */
static _Thread_local uint64_t wf_thread_deadline_ms = 0;

static int wf_budget_arm(sd_bus *bus) {
    if (wf_thread_deadline_ms == 0) {
        return 0;
    }
    uint64_t now = wf_now_ms();
    if (now >= wf_thread_deadline_ms) {
        return -ETIMEDOUT;
    }
    uint64_t remaining_ms = wf_thread_deadline_ms - now;
    uint64_t remaining_us = remaining_ms * 1000u;
    if (remaining_us > WF_NM_WORKER_TIMEOUT_US) {
        remaining_us = WF_NM_WORKER_TIMEOUT_US;
    }
    if (remaining_us < 1000u) {
        remaining_us = 1000u;
    }
    (void)sd_bus_set_method_call_timeout(bus, remaining_us);
    return 0;
}

static uint64_t wf_call_timeout_us(const sd_bus *bus) {
    (void)bus;
    uint64_t timeout_us = WF_NM_WORKER_TIMEOUT_US;
    if (wf_thread_deadline_ms != 0) {
        uint64_t now = wf_now_ms();
        if (now >= wf_thread_deadline_ms) {
            return 0;
        }
        uint64_t remaining_us = (wf_thread_deadline_ms - now) * 1000u;
        if (remaining_us < timeout_us) {
            timeout_us = remaining_us;
        }
    }
    if (timeout_us < 1000u) {
        timeout_us = 1000u;
    }
    return timeout_us;
}

static int wf_deadline_expired(void) {
    return wf_thread_deadline_ms != 0 && wf_now_ms() >= wf_thread_deadline_ms;
}

static sd_bus *wf_bus_open(uint64_t timeout_us) {
    sd_bus *bus = NULL;
    if (sd_bus_open_system(&bus) < 0 || bus == NULL) {
        if (bus != NULL) {
            sd_bus_flush_close_unref(bus);
        }
        return NULL;
    }
    (void)sd_bus_set_method_call_timeout(bus, timeout_us);
    return bus;
}

static void wf_bus_close(sd_bus *bus) {
    if (bus != NULL) {
        sd_bus_flush_close_unref(bus);
    }
}

static int wf_get_bool(sd_bus *bus, const char *path, const char *iface,
                       const char *prop, int *out) {
    int br = wf_budget_arm(bus);
    if (br < 0) {
        return br;
    }
    sd_bus_error err = SD_BUS_ERROR_NULL;
    int value = 0;
    int r = sd_bus_get_property_trivial(bus, WF_NM_SERVICE, path, iface, prop, &err, 'b', &value);
    sd_bus_error_free(&err);
    if (r < 0) {
        return r;
    }
    *out = value ? 1 : 0;
    return 0;
}

static int wf_get_uint32(sd_bus *bus, const char *path, const char *iface,
                         const char *prop, uint32_t *out) {
    int br = wf_budget_arm(bus);
    if (br < 0) {
        return br;
    }
    sd_bus_error err = SD_BUS_ERROR_NULL;
    uint32_t value = 0;
    int r = sd_bus_get_property_trivial(bus, WF_NM_SERVICE, path, iface, prop, &err, 'u', &value);
    sd_bus_error_free(&err);
    if (r < 0) {
        return r;
    }
    *out = value;
    return 0;
}

static int wf_get_uint8(sd_bus *bus, const char *path, const char *iface,
                        const char *prop, uint8_t *out) {
    int br = wf_budget_arm(bus);
    if (br < 0) {
        return br;
    }
    sd_bus_error err = SD_BUS_ERROR_NULL;
    uint8_t value = 0;
    int r = sd_bus_get_property_trivial(bus, WF_NM_SERVICE, path, iface, prop, &err, 'y', &value);
    sd_bus_error_free(&err);
    if (r < 0) {
        return r;
    }
    *out = value;
    return 0;
}

static int wf_get_int64(sd_bus *bus, const char *path, const char *iface,
                        const char *prop, int64_t *out) {
    int br = wf_budget_arm(bus);
    if (br < 0) {
        return br;
    }
    sd_bus_error err = SD_BUS_ERROR_NULL;
    int64_t value = 0;
    int r = sd_bus_get_property_trivial(bus, WF_NM_SERVICE, path, iface, prop, &err, 'x', &value);
    sd_bus_error_free(&err);
    if (r < 0) {
        return r;
    }
    *out = value;
    return 0;
}

static char *wf_get_string_dup(sd_bus *bus, const char *path, const char *iface,
                               const char *prop) {
    if (wf_budget_arm(bus) < 0) {
        return NULL;
    }
    sd_bus_error err = SD_BUS_ERROR_NULL;
    char *value = NULL;
    int r = sd_bus_get_property_string(bus, WF_NM_SERVICE, path, iface, prop, &err, &value);
    sd_bus_error_free(&err);
    if (r < 0 || value == NULL) {
        free(value);
        return NULL;
    }
    return value;
}

static char *wf_get_path_dup(sd_bus *bus, const char *path, const char *iface,
                             const char *prop) {
    if (wf_budget_arm(bus) < 0) {
        return NULL;
    }
    sd_bus_error err = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = NULL;
    int r = sd_bus_get_property(bus, WF_NM_SERVICE, path, iface, prop, &err, &reply, "o");
    if (r < 0 || reply == NULL) {
        sd_bus_error_free(&err);
        if (reply != NULL) {
            sd_bus_message_unref(reply);
        }
        return NULL;
    }
    const char *value = NULL;
    r = sd_bus_message_read(reply, "o", &value);
    char *dup = (r >= 0 && value != NULL) ? strdup(value) : NULL;
    sd_bus_message_unref(reply);
    sd_bus_error_free(&err);
    return dup;
}

/* Reads a byte array property. Returns 0 on success (len <= cap, even if too
 * large for the caller's semantic use), 1 when it did not fit cap (length is
 * still reported), or a negative sd-bus error. */
static int wf_get_ay(sd_bus *bus, const char *path, const char *iface,
                     const char *prop, uint8_t *out, size_t cap, size_t *out_len) {
    if (out_len == NULL) {
        return -EINVAL;
    }
    *out_len = 0;
    int br = wf_budget_arm(bus);
    if (br < 0) {
        return br;
    }
    sd_bus_error err = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = NULL;
    int r = sd_bus_get_property(bus, WF_NM_SERVICE, path, iface, prop, &err, &reply, "ay");
    sd_bus_error_free(&err);
    if (r < 0 || reply == NULL) {
        if (reply != NULL) {
            sd_bus_message_unref(reply);
        }
        return r < 0 ? r : -EIO;
    }
    const void *ptr = NULL;
    size_t len = 0;
    r = sd_bus_message_read_array(reply, 'y', &ptr, &len);
    if (r < 0) {
        sd_bus_message_unref(reply);
        return r;
    }
    *out_len = len;
    if (len > cap) {
        sd_bus_message_unref(reply);
        return 1;
    }
    if (len > 0 && out != NULL && ptr != NULL) {
        memcpy(out, ptr, len);
    }
    sd_bus_message_unref(reply);
    return 0;
}

typedef struct {
    int is_wifi;
    uint8_t ssid[WF_SSID_CAP];
    size_t ssid_len;
    char iface[WF_IFACE_CAP];
    int iface_invalid;
    char mode[32];
    int bssid_present;
    int bssid_valid;
    uint8_t bssid[6];
} WFConnSettings;

static int wf_connection_settings(sd_bus *bus, const char *conn_path,
                                  WFConnSettings *out);
static int wf_connection_ssid_from_active(sd_bus *bus, const char *active_path,
                                          uint8_t *ssid, size_t cap, size_t *len);
static int wf_active_connection_ssid(sd_bus *bus, const char *dev_path,
                                     uint8_t *ssid, size_t cap, size_t *len);
static int wf_list_connection_paths(sd_bus *bus, sd_bus_message **out_reply);
static void wf_sleep_ms(uint32_t ms);

static int wf_boottime_ms64(int64_t *out);
static int wf_timeout_error(int r);
static int wf_get_device_state_reason(sd_bus *bus, const char *dev_path,
                                      uint32_t *state_out, uint32_t *reason_out);
static void wf_join_events_pump(sd_bus *bus);

static int wf_read_power(sd_bus *bus, int *enabled, int *hardware) {
    int en = 0;
    int r = wf_get_bool(bus, WF_NM_PATH, WF_NM_IFACE, "WirelessEnabled", &en);
    if (r < 0) {
        return r;
    }
    int hw = 1;
    int br = wf_budget_arm(bus);
    if (br < 0) {
        return br;
    }
    sd_bus_error err = SD_BUS_ERROR_NULL;
    r = sd_bus_get_property_trivial(bus, WF_NM_SERVICE, WF_NM_PATH, WF_NM_IFACE,
                                    "WirelessHardwareEnabled", &err, 'b', &hw);
    if (r < 0) {
        /* Only a missing property means "not exposed"; assume hardware on.
         * Any other D-Bus failure is a real read failure. */
        if (sd_bus_error_has_name(&err, SD_BUS_ERROR_UNKNOWN_PROPERTY)) {
            hw = 1;
        } else {
            sd_bus_error_free(&err);
            return r;
        }
    }
    sd_bus_error_free(&err);
    *enabled = en;
    *hardware = hw ? 1 : 0;
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Wi-Fi device enumeration                                                   */
/* ------------------------------------------------------------------------- */

typedef struct {
    char *path;
    char *iface;
    uint32_t state;
    int32_t mode;
    int managed;
    char active_connection[WF_PATH_CAP];
    char active_ap[WF_PATH_CAP];
} WFDevice;

typedef struct {
    WFDevice *items;
    size_t count;
    size_t cap;
} WFDeviceList;

static void wf_copy_text(char *dst, size_t cap, const char *src) {
    if (dst == NULL || cap == 0) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    size_t len = strlen(src);
    if (len >= cap) {
        len = cap - 1u;
    }
    memcpy(dst, src, len);
    dst[len] = '\0';
}

static void wf_devices_free(WFDeviceList *list) {
    if (list == NULL) {
        return;
    }
    for (size_t i = 0; i < list->count; i++) {
        free(list->items[i].path);
        free(list->items[i].iface);
    }
    free(list->items);
    list->items = NULL;
    list->count = 0;
    list->cap = 0;
}

static int wf_devices_append(WFDeviceList *list, const char *path, const char *iface,
                             uint32_t state, int32_t mode, int managed,
                             const char *active_connection, const char *active_ap) {
    if (list->count == list->cap) {
        size_t next = list->cap == 0 ? 4u : list->cap * 2u;
        if (next < list->cap || next > SIZE_MAX / sizeof(WFDevice)) {
            return -ENOMEM;
        }
        WFDevice *items = realloc(list->items, next * sizeof(WFDevice));
        if (items == NULL) {
            return -ENOMEM;
        }
        list->items = items;
        list->cap = next;
    }
    char *p = strdup(path);
    char *i = strdup(iface != NULL ? iface : "");
    if (p == NULL || i == NULL) {
        free(p);
        free(i);
        return -ENOMEM;
    }
    WFDevice *d = &list->items[list->count];
    d->path = p;
    d->iface = i;
    d->state = state;
    d->mode = mode;
    d->managed = managed;
    wf_copy_text(d->active_connection, sizeof(d->active_connection), active_connection);
    wf_copy_text(d->active_ap, sizeof(d->active_ap), active_ap);
    list->count++;
    return 0;
}

/* Calls org.freedesktop.DBus.Properties.GetAll once for an object/interface. */
static int wf_get_all_props(sd_bus *bus, const char *path, const char *iface,
                            sd_bus_message **out_reply) {
    int br = wf_budget_arm(bus);
    if (br < 0) {
        return br;
    }
    sd_bus_error err = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = NULL;
    int r = sd_bus_call_method(bus, WF_NM_SERVICE, path, "org.freedesktop.DBus.Properties",
                               "GetAll", &err, &reply, "s", iface);
    sd_bus_error_free(&err);
    if (r < 0 || reply == NULL) {
        if (reply != NULL) {
            sd_bus_message_unref(reply);
        }
        return r < 0 ? r : -EIO;
    }
    *out_reply = reply;
    return 0;
}

typedef struct {
    uint32_t type;
    int has_type;
    char iface[WF_IFACE_CAP];
    uint32_t state;
    int has_state;
    int managed;
    char active_connection[WF_PATH_CAP];
} WFDeviceProps;

static int wf_parse_device_all(sd_bus_message *reply, WFDeviceProps *out) {
    memset(out, 0, sizeof(*out));
    out->managed = 1;
    int r = sd_bus_message_enter_container(reply, 'a', "{sv}");
    if (r < 0) {
        return r;
    }
    if (r == 0) {
        return 0;
    }
    for (;;) {
        r = sd_bus_message_enter_container(reply, 'e', "sv");
        if (r < 0) {
            return r;
        }
        if (r == 0) {
            break;
        }
        const char *key = NULL;
        r = sd_bus_message_read(reply, "s", &key);
        if (r < 0) {
            return r;
        }
        char vtype = 0;
        const char *vcontents = NULL;
        r = sd_bus_message_peek_type(reply, &vtype, &vcontents);
        if (r < 0) {
            return r;
        }
        int handled = 0;
        if (vtype == 'v' && vcontents != NULL && key != NULL) {
            if (strcmp(key, "DeviceType") == 0 && strcmp(vcontents, "u") == 0) {
                r = sd_bus_message_enter_container(reply, 'v', "u");
                if (r < 0) {
                    return r;
                }
                uint32_t v = 0;
                r = sd_bus_message_read(reply, "u", &v);
                if (r < 0) {
                    return r;
                }
                out->type = v;
                out->has_type = 1;
                handled = 1;
                r = sd_bus_message_exit_container(reply);
                if (r < 0) {
                    return r;
                }
            } else if (strcmp(key, "Interface") == 0 && strcmp(vcontents, "s") == 0) {
                r = sd_bus_message_enter_container(reply, 'v', "s");
                if (r < 0) {
                    return r;
                }
                const char *v = NULL;
                r = sd_bus_message_read(reply, "s", &v);
                if (r < 0) {
                    return r;
                }
                wf_copy_text(out->iface, sizeof(out->iface), v);
                handled = 1;
                r = sd_bus_message_exit_container(reply);
                if (r < 0) {
                    return r;
                }
            } else if (strcmp(key, "State") == 0 && strcmp(vcontents, "u") == 0) {
                r = sd_bus_message_enter_container(reply, 'v', "u");
                if (r < 0) {
                    return r;
                }
                uint32_t v = 0;
                r = sd_bus_message_read(reply, "u", &v);
                if (r < 0) {
                    return r;
                }
                out->state = v;
                out->has_state = 1;
                handled = 1;
                r = sd_bus_message_exit_container(reply);
                if (r < 0) {
                    return r;
                }
            } else if (strcmp(key, "Managed") == 0 && strcmp(vcontents, "b") == 0) {
                r = sd_bus_message_enter_container(reply, 'v', "b");
                if (r < 0) {
                    return r;
                }
                int v = 1;
                r = sd_bus_message_read(reply, "b", &v);
                if (r < 0) {
                    return r;
                }
                out->managed = v ? 1 : 0;
                handled = 1;
                r = sd_bus_message_exit_container(reply);
                if (r < 0) {
                    return r;
                }
            } else if (strcmp(key, "ActiveConnection") == 0 &&
                       strcmp(vcontents, "o") == 0) {
                r = sd_bus_message_enter_container(reply, 'v', "o");
                if (r < 0) {
                    return r;
                }
                const char *v = NULL;
                r = sd_bus_message_read(reply, "o", &v);
                if (r < 0) {
                    return r;
                }
                wf_copy_text(out->active_connection, sizeof(out->active_connection), v);
                handled = 1;
                r = sd_bus_message_exit_container(reply);
                if (r < 0) {
                    return r;
                }
            }
        }
        if (!handled) {
            r = sd_bus_message_skip(reply, "v");
            if (r < 0) {
                return r;
            }
        }
        r = sd_bus_message_exit_container(reply);
        if (r < 0) {
            return r;
        }
    }
    r = sd_bus_message_exit_container(reply);
    return r < 0 ? r : 0;
}

typedef struct {
    uint32_t mode;
    int has_mode;
    char active_ap[WF_PATH_CAP];
} WFWirelessProps;

static int wf_parse_wireless_all(sd_bus_message *reply, WFWirelessProps *out) {
    memset(out, 0, sizeof(*out));
    int r = sd_bus_message_enter_container(reply, 'a', "{sv}");
    if (r < 0) {
        return r;
    }
    if (r == 0) {
        return 0;
    }
    for (;;) {
        r = sd_bus_message_enter_container(reply, 'e', "sv");
        if (r < 0) {
            return r;
        }
        if (r == 0) {
            break;
        }
        const char *key = NULL;
        r = sd_bus_message_read(reply, "s", &key);
        if (r < 0) {
            return r;
        }
        char vtype = 0;
        const char *vcontents = NULL;
        r = sd_bus_message_peek_type(reply, &vtype, &vcontents);
        if (r < 0) {
            return r;
        }
        int handled = 0;
        if (vtype == 'v' && vcontents != NULL && key != NULL) {
            if (strcmp(key, "Mode") == 0 && strcmp(vcontents, "u") == 0) {
                r = sd_bus_message_enter_container(reply, 'v', "u");
                if (r < 0) {
                    return r;
                }
                uint32_t v = 0;
                r = sd_bus_message_read(reply, "u", &v);
                if (r < 0) {
                    return r;
                }
                out->mode = v;
                out->has_mode = 1;
                handled = 1;
                r = sd_bus_message_exit_container(reply);
                if (r < 0) {
                    return r;
                }
            } else if (strcmp(key, "ActiveAccessPoint") == 0 &&
                       strcmp(vcontents, "o") == 0) {
                r = sd_bus_message_enter_container(reply, 'v', "o");
                if (r < 0) {
                    return r;
                }
                const char *v = NULL;
                r = sd_bus_message_read(reply, "o", &v);
                if (r < 0) {
                    return r;
                }
                wf_copy_text(out->active_ap, sizeof(out->active_ap), v);
                handled = 1;
                r = sd_bus_message_exit_container(reply);
                if (r < 0) {
                    return r;
                }
            }
        }
        if (!handled) {
            r = sd_bus_message_skip(reply, "v");
            if (r < 0) {
                return r;
            }
        }
        r = sd_bus_message_exit_container(reply);
        if (r < 0) {
            return r;
        }
    }
    r = sd_bus_message_exit_container(reply);
    return r < 0 ? r : 0;
}

static int wf_enumerate_wifi(sd_bus *bus, WFDeviceList *out) {
    int br = wf_budget_arm(bus);
    if (br < 0) {
        return br;
    }
    sd_bus_error err = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = NULL;
    int r = sd_bus_call_method(bus, WF_NM_SERVICE, WF_NM_PATH, WF_NM_IFACE,
                               "GetDevices", &err, &reply, "");
    if (r < 0) {
        sd_bus_error_free(&err);
        return r;
    }
    sd_bus_error_free(&err);
    r = sd_bus_message_enter_container(reply, 'a', "o");
    int rc = r < 0 ? r : 0;
    if (r > 0) {
        const char *path = NULL;
        for (;;) {
            int rr = sd_bus_message_read(reply, "o", &path);
            if (rr < 0) {
                rc = rr;
                break;
            }
            if (rr == 0) {
                break;
            }
            sd_bus_message *dev_reply = NULL;
            int gr = wf_get_all_props(bus, path, WF_NM_IFACE_DEVICE, &dev_reply);
            if (gr < 0) {
                if (wf_timeout_error(gr) || wf_deadline_expired()) {
                    rc = gr;
                    break;
                }
                continue;
            }
            WFDeviceProps dp;
            int pr = wf_parse_device_all(dev_reply, &dp);
            sd_bus_message_unref(dev_reply);
            if (pr < 0) {
                rc = pr;
                break;
            }
            if (!dp.has_type || dp.type != WF_NM_DEVICE_TYPE_WIFI) {
                continue;
            }
            int32_t mode = -1;
            char active_ap[WF_PATH_CAP];
            active_ap[0] = '\0';
            if (dp.managed) {
                sd_bus_message *wreply = NULL;
                int wr = wf_get_all_props(bus, path, WF_NM_IFACE_WIRELESS, &wreply);
                if (wr < 0) {
                    if (wf_timeout_error(wr) || wf_deadline_expired()) {
                        rc = wr;
                        break;
                    }
                } else {
                    WFWirelessProps wp;
                    int wpr = wf_parse_wireless_all(wreply, &wp);
                    sd_bus_message_unref(wreply);
                    if (wpr < 0) {
                        rc = wpr;
                        break;
                    }
                    if (wp.has_mode) {
                        mode = (int32_t)wp.mode;
                    }
                    wf_copy_text(active_ap, sizeof(active_ap), wp.active_ap);
                }
            }
            int ar = wf_devices_append(out, path, dp.iface, dp.has_state ? dp.state : 0,
                                       mode, dp.managed, dp.active_connection, active_ap);
            if (ar < 0) {
                rc = ar;
                break;
            }
        }
        (void)sd_bus_message_exit_container(reply);
    }
    sd_bus_message_unref(reply);
    return rc;
}

static int wf_device_path_present(sd_bus *bus, const char *dev_path) {
    WFDeviceList devs = {0};
    int r = wf_enumerate_wifi(bus, &devs);
    if (r < 0) {
        /* A transient read failure is not evidence the adapter was removed. */
        wf_devices_free(&devs);
        return 1;
    }
    int present = 0;
    for (size_t i = 0; i < devs.count; i++) {
        if (devs.items[i].path != NULL && strcmp(devs.items[i].path, dev_path) == 0) {
            present = 1;
            break;
        }
    }
    wf_devices_free(&devs);
    return present;
}

static int32_t wf_primary_device_index(const WFDeviceList *devs) {
    if (devs == NULL || devs->count == 0) {
        return -1;
    }
    WFDeviceChoice *choices = calloc(devs->count, sizeof(WFDeviceChoice));
    if (choices == NULL) {
        return -1;
    }
    for (size_t i = 0; i < devs->count; i++) {
        choices[i].mode = devs->items[i].mode;
        choices[i].managed = devs->items[i].managed;
        choices[i].state = (int32_t)devs->items[i].state;
    }
    int32_t idx = wf_choose_wifi_device(choices, devs->count);
    free(choices);
    return idx;
}

/* ------------------------------------------------------------------------- */
/* Cached NetworkManager snapshot for main-thread reads                       */
/* ------------------------------------------------------------------------- */

typedef struct {
    uint8_t ssid[WF_SSID_CAP];
    uint32_t ssid_len;
    uint8_t bssid[WF_BSSID_CAP];
    uint32_t bssid_len;
    int32_t rssi;
    int32_t phy;
    int32_t security;
} WFCurrentSnap;

typedef struct {
    int power_state; /* -1 unavailable/no adapter, 0 off, 1 on */
    char iface[WF_IFACE_CAP];
    uint32_t iface_len;
    int current_rc;  /* -1 unavailable, 0 not connected, 1 connected, -2 bad SSID */
    WFCurrentSnap current;
    int device_state;
    char device_path[WF_PATH_CAP];
    char ap_path[WF_PATH_CAP];
    int saved_valid;
    char **saved;
    size_t *saved_len;
    size_t saved_count;
    uint64_t last_state_answer_ms;
    int stale;
} WFSnapshot;

static pthread_mutex_t g_snap_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_snap_cond = PTHREAD_COND_INITIALIZER;
static pthread_once_t g_snap_once = PTHREAD_ONCE_INIT;
static WFSnapshot g_snap = { .power_state = -1, .current_rc = -1 };
static int g_snap_attempt_seq = 0;
static int g_snap_first_wait_given_up = 0;
static int g_refresh_request_gen = 1;
static int g_refresh_completed_gen = 0;
static int g_wake_pipe[2] = { -1, -1 };

static void wf_snapshot_clear_lists(WFSnapshot *snap) {
    if (snap->saved != NULL) {
        for (size_t i = 0; i < snap->saved_count; i++) {
            free(snap->saved[i]);
        }
        free(snap->saved);
        snap->saved = NULL;
    }
    free(snap->saved_len);
    snap->saved_len = NULL;
    snap->saved_count = 0;
    snap->saved_valid = 0;
}

static void wf_snapshot_reset(WFSnapshot *snap) {
    memset(snap, 0, sizeof(*snap));
    snap->power_state = -1;
    snap->current_rc = -1;
}

static uint64_t wf_boot_ms(void) {
    int64_t v = 0;
    if (wf_boottime_ms64(&v) == 0 && v > 0) {
        return (uint64_t)v;
    }
    return wf_now_ms();
}

static void wf_snapshot_mark_stale_locked(WFSnapshot *snap) {
    snap->power_state = -1;
    snap->iface_len = 0;
    snap->iface[0] = '\0';
    snap->current_rc = -1;
    memset(&snap->current, 0, sizeof(snap->current));
    snap->device_path[0] = '\0';
    snap->ap_path[0] = '\0';
    wf_snapshot_clear_lists(snap);
    snap->stale = 1;
}

static void wf_snapshot_check_stale_locked(WFSnapshot *snap) {
    if (snap->stale || snap->last_state_answer_ms == 0) {
        return;
    }
    uint64_t now = wf_boot_ms();
    if (now > snap->last_state_answer_ms &&
        now - snap->last_state_answer_ms >= WF_SNAPSHOT_STALE_MS) {
        wf_snapshot_mark_stale_locked(snap);
    }
}

static void wf_wake_snapshot_thread(void) {
    if (g_wake_pipe[1] >= 0) {
        char b = 1;
        ssize_t wr = write(g_wake_pipe[1], &b, 1);
        (void)wr;
    }
}

static int wf_timeout_error(int r) {
    return r == -ETIMEDOUT || r == -EAGAIN;
}

static struct timespec wf_realtime_after_ms(uint64_t ms) {
    struct timespec ts;
    if (clock_gettime(CLOCK_REALTIME, &ts) != 0) {
        ts.tv_sec = 0;
        ts.tv_nsec = 0;
        return ts;
    }
    uint64_t add_sec = ms / 1000u;
    uint64_t add_nsec = (ms % 1000u) * 1000000u;
    ts.tv_sec += (time_t)add_sec;
    ts.tv_nsec += (long)add_nsec;
    if (ts.tv_nsec >= 1000000000L) {
        ts.tv_sec += 1;
        ts.tv_nsec -= 1000000000L;
    }
    return ts;
}

static int wf_snap_add_name(WFSnapshot *snap, const uint8_t *name, size_t len) {
    for (size_t i = 0; i < snap->saved_count; i++) {
        if (snap->saved_len[i] == len && memcmp(snap->saved[i], name, len) == 0) {
            return 0;
        }
    }
    char **names = realloc(snap->saved, (snap->saved_count + 1u) * sizeof(char *));
    if (names == NULL) {
        return -ENOMEM;
    }
    snap->saved = names;
    size_t *lens = realloc(snap->saved_len, (snap->saved_count + 1u) * sizeof(size_t));
    if (lens == NULL) {
        return -ENOMEM;
    }
    snap->saved_len = lens;
    char *copy = malloc(len + 1u);
    if (copy == NULL) {
        return -ENOMEM;
    }
    memcpy(copy, name, len);
    copy[len] = '\0';
    snap->saved[snap->saved_count] = copy;
    snap->saved_len[snap->saved_count] = len;
    snap->saved_count++;
    return 0;
}

typedef struct {
    uint8_t ssid[WF_SSID_CAP];
    size_t ssid_len;
    int ssid_present;
    int ssid_too_long;
    char hw[WF_BSSID_CAP];
    int has_hw;
    uint8_t strength;
    int has_strength;
    uint32_t freq;
    int has_freq;
    uint32_t bitrate;
    int has_rate;
    uint32_t flags;
    int has_flags;
    uint32_t wpa;
    int has_wpa;
    uint32_t rsn;
    int has_rsn;
} WFAPProps;

static int wf_parse_ap_all(sd_bus_message *reply, WFAPProps *out) {
    memset(out, 0, sizeof(*out));
    int r = sd_bus_message_enter_container(reply, 'a', "{sv}");
    if (r < 0) {
        return r;
    }
    if (r == 0) {
        return 0;
    }
    for (;;) {
        r = sd_bus_message_enter_container(reply, 'e', "sv");
        if (r < 0) {
            return r;
        }
        if (r == 0) {
            break;
        }
        const char *key = NULL;
        r = sd_bus_message_read(reply, "s", &key);
        if (r < 0) {
            return r;
        }
        char vtype = 0;
        const char *vcontents = NULL;
        r = sd_bus_message_peek_type(reply, &vtype, &vcontents);
        if (r < 0) {
            return r;
        }
        int handled = 0;
        if (vtype == 'v' && vcontents != NULL && key != NULL) {
            if (strcmp(key, "Ssid") == 0 && strcmp(vcontents, "ay") == 0) {
                r = sd_bus_message_enter_container(reply, 'v', "ay");
                if (r < 0) {
                    return r;
                }
                const void *ptr = NULL;
                size_t len = 0;
                r = sd_bus_message_read_array(reply, 'y', &ptr, &len);
                if (r < 0) {
                    return r;
                }
                out->ssid_present = 1;
                if (len > sizeof(out->ssid)) {
                    out->ssid_too_long = 1;
                } else if (len > 0 && ptr != NULL) {
                    memcpy(out->ssid, ptr, len);
                    out->ssid_len = len;
                }
                handled = 1;
                r = sd_bus_message_exit_container(reply);
                if (r < 0) {
                    return r;
                }
            } else if (strcmp(key, "HwAddress") == 0 && strcmp(vcontents, "s") == 0) {
                r = sd_bus_message_enter_container(reply, 'v', "s");
                if (r < 0) {
                    return r;
                }
                const char *v = NULL;
                r = sd_bus_message_read(reply, "s", &v);
                if (r < 0) {
                    return r;
                }
                wf_copy_text(out->hw, sizeof(out->hw), v);
                out->has_hw = 1;
                handled = 1;
                r = sd_bus_message_exit_container(reply);
                if (r < 0) {
                    return r;
                }
            } else if (strcmp(key, "Strength") == 0 && strcmp(vcontents, "y") == 0) {
                r = sd_bus_message_enter_container(reply, 'v', "y");
                if (r < 0) {
                    return r;
                }
                uint8_t v = 0;
                r = sd_bus_message_read(reply, "y", &v);
                if (r < 0) {
                    return r;
                }
                out->strength = v;
                out->has_strength = 1;
                handled = 1;
                r = sd_bus_message_exit_container(reply);
                if (r < 0) {
                    return r;
                }
            } else if ((strcmp(key, "Frequency") == 0 || strcmp(key, "MaxBitrate") == 0 ||
                        strcmp(key, "Flags") == 0 || strcmp(key, "WpaFlags") == 0 ||
                        strcmp(key, "RsnFlags") == 0) &&
                       strcmp(vcontents, "u") == 0) {
                r = sd_bus_message_enter_container(reply, 'v', "u");
                if (r < 0) {
                    return r;
                }
                uint32_t v = 0;
                r = sd_bus_message_read(reply, "u", &v);
                if (r < 0) {
                    return r;
                }
                if (strcmp(key, "Frequency") == 0) {
                    out->freq = v;
                    out->has_freq = 1;
                } else if (strcmp(key, "MaxBitrate") == 0) {
                    out->bitrate = v;
                    out->has_rate = 1;
                } else if (strcmp(key, "Flags") == 0) {
                    out->flags = v;
                    out->has_flags = 1;
                } else if (strcmp(key, "WpaFlags") == 0) {
                    out->wpa = v;
                    out->has_wpa = 1;
                } else {
                    out->rsn = v;
                    out->has_rsn = 1;
                }
                handled = 1;
                r = sd_bus_message_exit_container(reply);
                if (r < 0) {
                    return r;
                }
            }
        }
        if (!handled) {
            r = sd_bus_message_skip(reply, "v");
            if (r < 0) {
                return r;
            }
        }
        r = sd_bus_message_exit_container(reply);
        if (r < 0) {
            return r;
        }
    }
    r = sd_bus_message_exit_container(reply);
    return r < 0 ? r : 0;
}

static int wf_snapshot_read_current(sd_bus *bus, const WFDevice *dev,
                                    WFCurrentSnap *cur, int *rc_out,
                                    char *ap_path_out, size_t ap_path_cap) {
    memset(cur, 0, sizeof(*cur));
    *rc_out = 0;
    if (ap_path_out != NULL && ap_path_cap > 0) {
        ap_path_out[0] = '\0';
    }
    if (dev->state != WF_NM_DEVICE_STATE_ACTIVATED) {
        return 0;
    }
    char ap_path[WF_PATH_CAP];
    wf_copy_text(ap_path, sizeof(ap_path), dev->active_ap);
    if (strcmp(ap_path, "/") == 0) {
        ap_path[0] = '\0';
    }
    if (ap_path[0] != '\0' && ap_path_out != NULL && ap_path_cap > 0) {
        wf_copy_text(ap_path_out, ap_path_cap, ap_path);
    }

    WFAPProps ap;
    memset(&ap, 0, sizeof(ap));
    if (ap_path[0] != '\0') {
        sd_bus_message *reply = NULL;
        int r = wf_get_all_props(bus, ap_path, WF_NM_IFACE_AP, &reply);
        if (r < 0) {
            if (wf_timeout_error(r) || wf_deadline_expired()) {
                return r;
            }
        } else {
            r = wf_parse_ap_all(reply, &ap);
            sd_bus_message_unref(reply);
            if (r < 0) {
                return r;
            }
        }
    }

    uint8_t name[WF_SSID_CAP];
    size_t name_len = 0;
    int got_name = 0;
    if (ap.ssid_present) {
        if (ap.ssid_too_long) {
            *rc_out = -2;
            return 0;
        }
        if (ap.ssid_len > 0 && !wf_is_redacted(ap.ssid, ap.ssid_len)) {
            if (!wf_utf8_valid(ap.ssid, ap.ssid_len)) {
                *rc_out = -2;
                return 0;
            }
            memcpy(name, ap.ssid, ap.ssid_len);
            name_len = ap.ssid_len;
            got_name = 1;
        }
    }
    if (!got_name) {
        size_t fallback_len = 0;
        if (wf_active_connection_ssid(bus, dev->path, name, sizeof(name), &fallback_len) == 0) {
            name_len = fallback_len;
            got_name = 1;
        }
        if (wf_deadline_expired()) {
            return -ETIMEDOUT;
        }
    }
    if (!got_name) {
        *rc_out = 0;
        return 0;
    }
    memcpy(cur->ssid, name, name_len);
    cur->ssid_len = (uint32_t)name_len;
    cur->security = WF_SECURITY_UNKNOWN;
    cur->phy = WF_PHY_UNKNOWN;
    if (ap.has_strength) {
        cur->rssi = wf_nm_strength_to_dbm(ap.strength);
    }
    if (ap.has_hw) {
        size_t blen = strlen(ap.hw);
        if (blen > 0 && blen < (size_t)WF_BSSID_CAP &&
            wf_bssid_text_valid(ap.hw, blen)) {
            memcpy(cur->bssid, ap.hw, blen);
            cur->bssid_len = (uint32_t)blen;
        }
    }
    if (ap.has_freq && ap.has_rate) {
        cur->phy = wf_nm_phy_mode(ap.freq, ap.bitrate);
    } else if (ap.has_freq) {
        cur->phy = wf_nm_phy_mode(ap.freq, 0);
    }
    if (ap.has_flags && ap.has_wpa && ap.has_rsn) {
        cur->security = wf_nm_security(ap.flags, ap.wpa, ap.rsn);
    }
    *rc_out = 1;
    return 0;
}

static int wf_snapshot_collect_saved(sd_bus *bus, const char *selected_iface,
                                     WFSnapshot *snap) {
    sd_bus_message *reply = NULL;
    int r = wf_list_connection_paths(bus, &reply);
    if (r < 0) {
        return r;
    }
    r = sd_bus_message_enter_container(reply, 'a', "o");
    if (r < 0) {
        sd_bus_message_unref(reply);
        return r;
    }
    int rc = 0;
    if (r > 0) {
        const char *path = NULL;
        for (;;) {
            int rr = sd_bus_message_read(reply, "o", &path);
            if (rr < 0) {
                rc = rr;
                break;
            }
            if (rr == 0) {
                break;
            }
            WFConnSettings fs;
            int sr = wf_connection_settings(bus, path, &fs);
            if (wf_timeout_error(sr) || wf_deadline_expired()) {
                rc = -ETIMEDOUT;
                break;
            }
            if (sr < 0) {
                /* Skip one unreadable saved connection, keep the rest. */
                continue;
            }
            if (!fs.is_wifi || !wf_ssid_is_usable(fs.ssid, fs.ssid_len)) {
                continue;
            }
            if (!wf_wifi_mode_is_client(fs.mode) || fs.iface_invalid) {
                continue;
            }
            if (fs.iface[0] != '\0' &&
                (selected_iface == NULL || selected_iface[0] == '\0' ||
                 strcmp(fs.iface, selected_iface) != 0)) {
                continue;
            }
            if (fs.bssid_present && !fs.bssid_valid) {
                continue;
            }
            if (wf_snap_add_name(snap, fs.ssid, fs.ssid_len) < 0) {
                rc = -ENOMEM;
                break;
            }
        }
        if (rc == 0) {
            (void)sd_bus_message_exit_container(reply);
        }
    }
    sd_bus_message_unref(reply);
    if (rc == 0) {
        snap->saved_valid = 1;
    }
    return rc;
}

static int wf_snapshot_refresh_state(sd_bus **bus_ptr, WFSnapshot *next) {
    wf_snapshot_reset(next);
    if (*bus_ptr == NULL) {
        *bus_ptr = wf_bus_open(WF_NM_WORKER_TIMEOUT_US);
        if (*bus_ptr == NULL) {
            return -1;
        }
    }
    sd_bus *bus = *bus_ptr;
    wf_thread_deadline_ms = 0;
    int result = -1;
    WFDeviceList devs = {0};
    int r = wf_enumerate_wifi(bus, &devs);
    if (r < 0) {
        result = wf_timeout_error(r) ? 0 : -1;
        goto done;
    }
    int32_t idx = wf_primary_device_index(&devs);
    if (idx >= 0) {
        const WFDevice *d = &devs.items[idx];
        wf_copy_text(next->iface, sizeof(next->iface), d->iface);
        next->iface_len = (uint32_t)strlen(next->iface);
        next->device_state = (int)d->state;
        wf_copy_text(next->device_path, sizeof(next->device_path), d->path);
    }
    int enabled = 0;
    int hardware = 0;
    r = wf_read_power(bus, &enabled, &hardware);
    if (r < 0) {
        result = wf_timeout_error(r) ? 0 : -1;
        goto done;
    }
    next->power_state = idx < 0 ? -1 : ((enabled && hardware) ? 1 : 0);
    next->current_rc = idx < 0 ? -1 : 0;
    if (idx >= 0 && next->power_state == 1) {
        r = wf_snapshot_read_current(bus, &devs.items[idx], &next->current,
                                     &next->current_rc, next->ap_path,
                                     sizeof(next->ap_path));
        if (r < 0) {
            result = wf_timeout_error(r) ? 0 : -1;
            goto done;
        }
    }
    result = 1;

done:
    wf_devices_free(&devs);
    if (result < 0) {
        wf_bus_close(*bus_ptr);
        *bus_ptr = NULL;
    }
    return result;
}

static int wf_snapshot_refresh_saved(sd_bus **bus_ptr, WFSnapshot *next,
                                     const char *selected_iface) {
    wf_snapshot_reset(next);
    if (*bus_ptr == NULL) {
        *bus_ptr = wf_bus_open(WF_NM_WORKER_TIMEOUT_US);
        if (*bus_ptr == NULL) {
            return -1;
        }
    }
    sd_bus *bus = *bus_ptr;
    wf_thread_deadline_ms = 0;
    int r = wf_snapshot_collect_saved(bus, selected_iface, next);
    int result;
    if (r == 0) {
        result = 1;
    } else {
        result = wf_timeout_error(r) ? 0 : -1;
    }
    if (result != 1) {
        wf_snapshot_clear_lists(next);
    }
    if (result < 0) {
        wf_bus_close(*bus_ptr);
        *bus_ptr = NULL;
    }
    return result;
}

static void wf_snapshot_publish_state(WFSnapshot *next, int *recovered_stale) {
    uint64_t now_answer = wf_boot_ms();
    pthread_mutex_lock(&g_snap_mutex);
    int was_stale = g_snap.stale;
    g_snap.power_state = next->power_state;
    memcpy(g_snap.iface, next->iface, sizeof(g_snap.iface));
    g_snap.iface_len = next->iface_len;
    g_snap.current_rc = next->current_rc;
    g_snap.current = next->current;
    g_snap.device_state = next->device_state;
    wf_copy_text(g_snap.device_path, sizeof(g_snap.device_path), next->device_path);
    wf_copy_text(g_snap.ap_path, sizeof(g_snap.ap_path), next->ap_path);
    g_snap.last_state_answer_ms = now_answer;
    g_snap.stale = 0;
    if (recovered_stale != NULL) {
        *recovered_stale = was_stale;
    }
    pthread_cond_broadcast(&g_snap_cond);
    pthread_mutex_unlock(&g_snap_mutex);
}

static void wf_snapshot_publish_saved(WFSnapshot *next, int valid) {
    int discard = 0;
    pthread_mutex_lock(&g_snap_mutex);
    if (valid && !g_snap.stale) {
        wf_snapshot_clear_lists(&g_snap);
        g_snap.saved = next->saved;
        g_snap.saved_len = next->saved_len;
        g_snap.saved_count = next->saved_count;
        g_snap.saved_valid = next->saved_valid;
        next->saved = NULL;
        next->saved_len = NULL;
        next->saved_count = 0;
        next->saved_valid = 0;
    } else {
        wf_snapshot_clear_lists(&g_snap);
        discard = 1;
    }
    pthread_cond_broadcast(&g_snap_cond);
    pthread_mutex_unlock(&g_snap_mutex);
    if (discard) {
        wf_snapshot_clear_lists(next);
    }
}

typedef struct {
    int state_dirty;
    int saved_dirty;
    int reconnect;
} WFSignalState;

static int wf_sig_saved_changed(sd_bus_message *m, void *userdata,
                                sd_bus_error *ret_error) {
    (void)m;
    (void)ret_error;
    WFSignalState *sig = (WFSignalState *)userdata;
    if (sig != NULL) {
        sig->saved_dirty = 1;
    }
    return 0;
}

static int wf_sig_devices_changed(sd_bus_message *m, void *userdata,
                                  sd_bus_error *ret_error) {
    (void)ret_error;
    WFSignalState *sig = (WFSignalState *)userdata;
    const char *member = sd_bus_message_get_member(m);
    if (sig != NULL && member != NULL &&
        (strcmp(member, "DeviceAdded") == 0 ||
         strcmp(member, "DeviceRemoved") == 0)) {
        sig->state_dirty = 1;
        sig->saved_dirty = 1;
    }
    return 0;
}

static int wf_signal_prop_relevant(const char *iface, const char *key) {
    if (iface == NULL || key == NULL) {
        return 0;
    }
    if (strcmp(iface, WF_NM_IFACE_AP) == 0) {
        return strcmp(key, "Ssid") == 0 || strcmp(key, "HwAddress") == 0 ||
               strcmp(key, "Frequency") == 0 || strcmp(key, "MaxBitrate") == 0 ||
               strcmp(key, "Flags") == 0 || strcmp(key, "WpaFlags") == 0 ||
               strcmp(key, "RsnFlags") == 0;
    }
    if (strcmp(iface, WF_NM_IFACE_DEVICE) == 0) {
        return strcmp(key, "State") == 0 ||
               strcmp(key, "ActiveConnection") == 0 ||
               strcmp(key, "Managed") == 0 ||
               strcmp(key, "DeviceType") == 0 ||
               strcmp(key, "Interface") == 0;
    }
    if (strcmp(iface, WF_NM_IFACE_WIRELESS) == 0) {
        return strcmp(key, "ActiveAccessPoint") == 0 ||
               strcmp(key, "Mode") == 0;
    }
    if (strcmp(iface, WF_NM_IFACE_ACTIVE) == 0) {
        return strcmp(key, "State") == 0 ||
               strcmp(key, "Connection") == 0;
    }
    if (strcmp(iface, WF_NM_IFACE) == 0) {
        return strcmp(key, "WirelessEnabled") == 0 ||
               strcmp(key, "WirelessHardwareEnabled") == 0;
    }
    return 0;
}

static int wf_sig_properties_changed(sd_bus_message *m, void *userdata,
                                     sd_bus_error *ret_error) {
    (void)ret_error;
    WFSignalState *sig = (WFSignalState *)userdata;
    if (sig == NULL) {
        return 0;
    }
    const char *path = sd_bus_message_get_path(m);
    const char *iface = NULL;
    if (sd_bus_message_read(m, "s", &iface) < 0) {
        return 0;
    }
    int relevant = 0;
    int r = sd_bus_message_enter_container(m, 'a', "{sv}");
    if (r > 0) {
        for (;;) {
            r = sd_bus_message_enter_container(m, 'e', "sv");
            if (r < 0) {
                return 0;
            }
            if (r == 0) {
                break;
            }
            const char *key = NULL;
            if (sd_bus_message_read(m, "s", &key) < 0) {
                return 0;
            }
            if (wf_signal_prop_relevant(iface, key)) {
                relevant = 1;
            }
            if (sd_bus_message_skip(m, "v") < 0) {
                return 0;
            }
            if (sd_bus_message_exit_container(m) < 0) {
                return 0;
            }
        }
        if (sd_bus_message_exit_container(m) < 0) {
            return 0;
        }
    }
    r = sd_bus_message_enter_container(m, 'a', "s");
    if (r > 0) {
        for (;;) {
            const char *inv = NULL;
            r = sd_bus_message_read(m, "s", &inv);
            if (r <= 0) {
                break;
            }
            if (wf_signal_prop_relevant(iface, inv)) {
                relevant = 1;
            }
        }
        (void)sd_bus_message_exit_container(m);
    }
    if (!relevant || path == NULL || iface == NULL) {
        return 0;
    }
    if (strcmp(iface, WF_NM_IFACE_AP) == 0) {
        pthread_mutex_lock(&g_snap_mutex);
        int is_current = g_snap.ap_path[0] != '\0' &&
                         strcmp(path, g_snap.ap_path) == 0;
        pthread_mutex_unlock(&g_snap_mutex);
        if (is_current) {
            sig->state_dirty = 1;
        }
        return 0;
    }
    sig->state_dirty = 1;
    return 0;
}

static int wf_sig_name_owner_changed(sd_bus_message *m, void *userdata,
                                     sd_bus_error *ret_error) {
    (void)ret_error;
    WFSignalState *sig = (WFSignalState *)userdata;
    const char *name = NULL;
    const char *old_owner = NULL;
    const char *new_owner = NULL;
    if (sd_bus_message_read(m, "sss", &name, &old_owner, &new_owner) < 0) {
        return 0;
    }
    (void)old_owner;
    if (sig != NULL && name != NULL && strcmp(name, WF_NM_SERVICE) == 0) {
        sig->state_dirty = 1;
        if (new_owner != NULL && new_owner[0] != '\0') {
            sig->saved_dirty = 1;
        }
        sig->reconnect = 1;
    }
    return 0;
}

static sd_bus *wf_signal_bus_open(WFSignalState *sig) {
    sd_bus *bus = NULL;
    if (sd_bus_open_system(&bus) < 0 || bus == NULL) {
        if (bus != NULL) {
            sd_bus_flush_close_unref(bus);
        }
        return NULL;
    }
    (void)sd_bus_set_method_call_timeout(bus, 2000000ULL);
    int r = sd_bus_add_match(
        bus, NULL,
        "type='signal',sender='org.freedesktop.NetworkManager',"
        "interface='org.freedesktop.DBus.Properties',member='PropertiesChanged'",
        wf_sig_properties_changed, sig);
    if (r >= 0) {
        r = sd_bus_add_match(
            bus, NULL,
            "type='signal',sender='org.freedesktop.NetworkManager',"
            "interface='org.freedesktop.NetworkManager.Settings'",
            wf_sig_saved_changed, sig);
    }
    if (r >= 0) {
        r = sd_bus_add_match(
            bus, NULL,
            "type='signal',sender='org.freedesktop.NetworkManager',"
            "interface='org.freedesktop.NetworkManager.Settings.Connection'",
            wf_sig_saved_changed, sig);
    }
    if (r >= 0) {
        r = sd_bus_add_match(
            bus, NULL,
            "type='signal',sender='org.freedesktop.NetworkManager',"
            "interface='org.freedesktop.NetworkManager'",
            wf_sig_devices_changed, sig);
    }
    if (r >= 0) {
        r = sd_bus_add_match(
            bus, NULL,
            "type='signal',sender='org.freedesktop.DBus',"
            "path='/org/freedesktop/DBus',interface='org.freedesktop.DBus',"
            "member='NameOwnerChanged',arg0='org.freedesktop.NetworkManager'",
            wf_sig_name_owner_changed, sig);
    }
    if (r < 0 || sd_bus_flush(bus) < 0) {
        sd_bus_flush_close_unref(bus);
        return NULL;
    }
    return bus;
}

static int wf_signal_pump(sd_bus *bus) {
    int r;
    while ((r = sd_bus_process(bus, NULL)) > 0) {
    }
    return r;
}

static int wf_snapshot_wait(sd_bus *signal_bus, uint64_t max_ms, int *resumed) {
    struct pollfd fds[2];
    nfds_t n = 0;
    if (signal_bus != NULL) {
        int fd = sd_bus_get_fd(signal_bus);
        if (fd >= 0) {
            short ev = sd_bus_get_events(signal_bus);
            if (ev <= 0) {
                ev = POLLIN;
            }
            fds[n].fd = fd;
            fds[n].events = ev;
            fds[n].revents = 0;
            n++;
        }
    }
    int wake_idx = -1;
    if (g_wake_pipe[0] >= 0) {
        wake_idx = (int)n;
        fds[n].fd = g_wake_pipe[0];
        fds[n].events = POLLIN;
        fds[n].revents = 0;
        n++;
    }
    int timeout = max_ms > 1000u ? 1000 : (int)max_ms;
    if (timeout < 0) {
        timeout = 0;
    }
    uint64_t boot0 = wf_boot_ms();
    int pr = n > 0 ? poll(fds, n, timeout) : 0;
    uint64_t boot1 = wf_boot_ms();
    if (resumed != NULL) {
        *resumed = boot1 > boot0 &&
                   (boot1 - boot0) > (uint64_t)timeout + 1500u;
    }
    if (pr > 0 && wake_idx >= 0 && (fds[wake_idx].revents & POLLIN)) {
        char buf[64];
        while (read(g_wake_pipe[0], buf, sizeof(buf)) > 0) {
        }
    }
    return pr;
}

static void *wf_snapshot_thread(void *arg) {
    (void)arg;
    sd_bus *refresh_bus = NULL;
    sd_bus *signal_bus = NULL;
    WFSignalState sig;
    memset(&sig, 0, sizeof(sig));
    sig.state_dirty = 1;
    uint64_t next_safety_ms = 0;
    uint64_t next_strength_ms = 0;
    unsigned changing_level = 0;
    int saved_done_gen = 1;
    int had_signal_bus = 0;

    for (;;) {
        if (sig.reconnect) {
            if (signal_bus != NULL) {
                sd_bus_flush_close_unref(signal_bus);
                signal_bus = NULL;
            }
            sig.reconnect = 0;
        }
        if (signal_bus == NULL) {
            signal_bus = wf_signal_bus_open(&sig);
            if (signal_bus != NULL) {
                if (had_signal_bus) {
                    sig.state_dirty = 1;
                    sig.saved_dirty = 1;
                }
                had_signal_bus = 1;
            }
        }
        if (signal_bus != NULL) {
            int pump = wf_signal_pump(signal_bus);
            if (pump < 0) {
                sd_bus_flush_close_unref(signal_bus);
                signal_bus = NULL;
                had_signal_bus = 1;
                sig.state_dirty = 1;
                sig.saved_dirty = 1;
            }
        }

        pthread_mutex_lock(&g_snap_mutex);
        wf_snapshot_check_stale_locked(&g_snap);
        int req_gen = g_refresh_request_gen;
        pthread_mutex_unlock(&g_snap_mutex);

        int state_signal = sig.state_dirty;
        int saved_signal = sig.saved_dirty;
        int want_saved = saved_signal || req_gen > saved_done_gen;
        sig.saved_dirty = 0;
        uint64_t now_ms = wf_now_ms();
        int want_state = state_signal || next_safety_ms == 0 ||
                         now_ms >= next_safety_ms;
        sig.state_dirty = 0;

        if (want_state) {
            WFSnapshot next;
            int r = wf_snapshot_refresh_state(&refresh_bus, &next);
            if (r == 1) {
                int recovered = 0;
                wf_snapshot_publish_state(&next, &recovered);
                uint64_t done = wf_now_ms();
                uint64_t refresh_ms;
                if (wf_device_state_is_changing((uint32_t)next.device_state)) {
                    refresh_ms = wf_snapshot_changing_delay_ms(changing_level);
                    if (changing_level < 5u) {
                        changing_level++;
                    }
                } else {
                    changing_level = 0;
                    refresh_ms = WF_SNAPSHOT_SAFETY_MS;
                }
                next_safety_ms = done + refresh_ms;
                next_strength_ms = 0;
                if (recovered) {
                    sig.saved_dirty = 1;
                    want_saved = 1;
                }
            } else {
                next_safety_ms = wf_now_ms() + WF_SNAPSHOT_RETRY_MS;
            }
            pthread_mutex_lock(&g_snap_mutex);
            g_snap_attempt_seq++;
            pthread_cond_broadcast(&g_snap_cond);
            pthread_mutex_unlock(&g_snap_mutex);
        }

        if (want_saved) {
            char iface[WF_IFACE_CAP];
            iface[0] = '\0';
            pthread_mutex_lock(&g_snap_mutex);
            wf_snapshot_check_stale_locked(&g_snap);
            if (g_snap.iface_len < sizeof(iface) && g_snap.iface_len > 0) {
                memcpy(iface, g_snap.iface, g_snap.iface_len);
                iface[g_snap.iface_len] = '\0';
            }
            int req_capture = g_refresh_request_gen > req_gen
                                  ? g_refresh_request_gen
                                  : req_gen;
            pthread_mutex_unlock(&g_snap_mutex);
            WFSnapshot next;
            int r = wf_snapshot_refresh_saved(&refresh_bus, &next, iface);
            wf_snapshot_publish_saved(&next, r == 1 ? 1 : 0);
            pthread_mutex_lock(&g_snap_mutex);
            if (req_capture > saved_done_gen) {
                saved_done_gen = req_capture;
            }
            g_refresh_completed_gen = saved_done_gen;
            g_snap_attempt_seq++;
            pthread_cond_broadcast(&g_snap_cond);
            pthread_mutex_unlock(&g_snap_mutex);
        }

        int strength_due = 0;
        int connected = 0;
        uint64_t stale_wait_ms = 0;
        char ap_path[WF_PATH_CAP];
        ap_path[0] = '\0';
        pthread_mutex_lock(&g_snap_mutex);
        wf_snapshot_check_stale_locked(&g_snap);
        if (!g_snap.stale && g_snap.current_rc == 1 && g_snap.ap_path[0] != '\0') {
            connected = 1;
            uint64_t n = wf_now_ms();
            if (next_strength_ms == 0) {
                next_strength_ms = n + WF_SNAPSHOT_STRENGTH_MS;
            } else if (n >= next_strength_ms) {
                strength_due = 1;
                wf_copy_text(ap_path, sizeof(ap_path), g_snap.ap_path);
            }
        } else {
            /* No applicable strength timer when not connected/stale. */
            next_strength_ms = 0;
        }
        if (!g_snap.stale && g_snap.last_state_answer_ms != 0) {
            uint64_t boot_now = wf_boot_ms();
            uint64_t stale_at = g_snap.last_state_answer_ms + WF_SNAPSHOT_STALE_MS;
            if (stale_at <= boot_now) {
                wf_snapshot_mark_stale_locked(&g_snap);
                connected = 0;
                strength_due = 0;
                next_strength_ms = 0;
                ap_path[0] = '\0';
            } else {
                stale_wait_ms = stale_at - boot_now;
            }
        }
        pthread_mutex_unlock(&g_snap_mutex);

        if (strength_due) {
            if (refresh_bus == NULL) {
                refresh_bus = wf_bus_open(WF_NM_WORKER_TIMEOUT_US);
            }
            if (refresh_bus != NULL) {
                wf_thread_deadline_ms = 0;
                uint8_t strength = 0;
                int sr = wf_get_uint8(refresh_bus, ap_path, WF_NM_IFACE_AP,
                                      "Strength", &strength);
                if (sr == 0) {
                    int32_t rssi = wf_nm_strength_to_dbm(strength);
                    pthread_mutex_lock(&g_snap_mutex);
                    if (!g_snap.stale && g_snap.current_rc == 1 &&
                        strcmp(g_snap.ap_path, ap_path) == 0) {
                        g_snap.current.rssi = rssi;
                    }
                    pthread_mutex_unlock(&g_snap_mutex);
                } else if (!wf_timeout_error(sr)) {
                    sig.state_dirty = 1;
                }
            }
            next_strength_ms = wf_now_ms() + WF_SNAPSHOT_STRENGTH_MS;
            continue;
        }

        /* Build the wait only from timers that apply in the current state. */
        uint64_t now = wf_now_ms();
        uint64_t wait_ms = 1000;
        if (next_safety_ms > 0) {
            if (next_safety_ms <= now) {
                wait_ms = 0;
            } else {
                uint64_t d = next_safety_ms - now;
                if (d < wait_ms) {
                    wait_ms = d;
                }
            }
        }
        if (connected && next_strength_ms > 0) {
            if (next_strength_ms <= now) {
                wait_ms = 0;
            } else {
                uint64_t d = next_strength_ms - now;
                if (d < wait_ms) {
                    wait_ms = d;
                }
            }
        }
        if (stale_wait_ms > 0 && stale_wait_ms < wait_ms) {
            wait_ms = stale_wait_ms;
        }
        if (wait_ms == 0) {
            /* Due work is performed by the next pass; never spin in poll(0). */
            continue;
        }
        int resumed = 0;
        (void)wf_snapshot_wait(signal_bus, wait_ms, &resumed);
        if (resumed) {
            sig.state_dirty = 1;
            sig.saved_dirty = 1;
            sig.reconnect = 1;
            next_safety_ms = 0;
            next_strength_ms = 0;
        }
    }
    return NULL;
}

static void wf_snapshot_start_once(void) {
    if (pipe2(g_wake_pipe, O_NONBLOCK | O_CLOEXEC) != 0) {
        g_wake_pipe[0] = -1;
        g_wake_pipe[1] = -1;
    }
    pthread_t thread;
    if (pthread_create(&thread, NULL, wf_snapshot_thread, NULL) == 0) {
        (void)pthread_detach(thread);
    }
}

static void wf_snapshot_ensure_started(void) {
    (void)pthread_once(&g_snap_once, wf_snapshot_start_once);
}

static void wf_snapshot_wait_first(void) {
    pthread_mutex_lock(&g_snap_mutex);
    if (g_snap_attempt_seq == 0 && !g_snap_first_wait_given_up) {
        uint64_t deadline = wf_now_ms() + WF_SNAPSHOT_FIRST_WAIT_MS;
        while (g_snap_attempt_seq == 0) {
            uint64_t now = wf_now_ms();
            if (now >= deadline) {
                g_snap_first_wait_given_up = 1;
                break;
            }
            struct timespec ts = wf_realtime_after_ms(deadline - now);
            int cr = pthread_cond_timedwait(&g_snap_cond, &g_snap_mutex, &ts);
            if (cr == ETIMEDOUT) {
                g_snap_first_wait_given_up = 1;
                break;
            }
        }
    }
    pthread_mutex_unlock(&g_snap_mutex);
}

/* ------------------------------------------------------------------------- */
/* Synchronous reads: cached snapshot, never D-Bus on the main thread         */
/* ------------------------------------------------------------------------- */

int32_t wf_wifi_power(void) {
    wf_snapshot_ensure_started();
    wf_snapshot_wait_first();
    pthread_mutex_lock(&g_snap_mutex);
    wf_snapshot_check_stale_locked(&g_snap);
    int32_t rc = g_snap.stale ? -1 : g_snap.power_state;
    pthread_mutex_unlock(&g_snap_mutex);
    return rc;
}

int32_t wf_wifi_iface(uint8_t *out, uint64_t cap) {
    wf_snapshot_ensure_started();
    wf_snapshot_wait_first();
    pthread_mutex_lock(&g_snap_mutex);
    wf_snapshot_check_stale_locked(&g_snap);
    int32_t rc = -1;
    if (!g_snap.stale && g_snap.iface_len > 0) {
        if ((uint64_t)g_snap.iface_len > cap) {
            rc = -2;
        } else if (out == NULL) {
            rc = -1;
        } else {
            memcpy(out, g_snap.iface, g_snap.iface_len);
            rc = (int32_t)g_snap.iface_len;
        }
    }
    pthread_mutex_unlock(&g_snap_mutex);
    return rc;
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
    if (ssid_len == NULL || bssid_len == NULL || rssi == NULL || phy == NULL ||
        security == NULL) {
        return -1;
    }
    wf_snapshot_ensure_started();
    wf_snapshot_wait_first();
    pthread_mutex_lock(&g_snap_mutex);
    wf_snapshot_check_stale_locked(&g_snap);
    int32_t rc = g_snap.stale ? -1 : g_snap.current_rc;
    if (rc == 1) {
        const WFCurrentSnap *cur = &g_snap.current;
        if (cur->ssid_len == 0 || (uint64_t)cur->ssid_len > ssid_cap) {
            rc = -2;
        } else if (ssid == NULL) {
            rc = -1;
        } else {
            memcpy(ssid, cur->ssid, cur->ssid_len);
            *ssid_len = cur->ssid_len;
            *rssi = cur->rssi;
            if (with_details != 0) {
                if (cur->bssid_len > 0 && (uint64_t)cur->bssid_len <= bssid_cap &&
                    bssid != NULL) {
                    memcpy(bssid, cur->bssid, cur->bssid_len);
                    *bssid_len = cur->bssid_len;
                }
                *phy = cur->phy;
                *security = cur->security;
            }
        }
    }
    pthread_mutex_unlock(&g_snap_mutex);
    return rc;
}

/* ------------------------------------------------------------------------- */
/* Async scan                                                                 */
/* ------------------------------------------------------------------------- */

typedef struct {
    uint8_t ssid[WF_SSID_CAP];
    uint8_t bssid[WF_BSSID_CAP];
    uint32_t ssid_len;
    uint32_t bssid_len;
    int32_t rssi;
    int32_t phy;
    int32_t security;
} WFNetRecord;

typedef struct {
    WFNetRecord *items;
    size_t count;
    size_t cap;
} WFRecordList;

typedef struct {
    pthread_t thread;
    _Atomic int32_t state;
    int32_t count;
    WFNetRecord *nets;
} WFScanJob;

static void wf_records_free(WFRecordList *list) {
    free(list->items);
    list->items = NULL;
    list->count = 0;
    list->cap = 0;
}

static int wf_records_append(WFRecordList *list, const WFNetRecord *rec) {
    if (list->count >= (size_t)INT32_MAX) {
        return -ENOMEM;
    }
    if (list->count == list->cap) {
        size_t next = list->cap == 0 ? 16u : list->cap * 2u;
        if (next < list->cap || next > SIZE_MAX / sizeof(WFNetRecord)) {
            return -ENOMEM;
        }
        WFNetRecord *items = realloc(list->items, next * sizeof(WFNetRecord));
        if (items == NULL) {
            return -ENOMEM;
        }
        list->items = items;
        list->cap = next;
    }
    list->items[list->count++] = *rec;
    return 0;
}

static int wf_read_ap_record(sd_bus *bus, const char *ap_path, WFRecordList *records) {
    uint8_t name[WF_SSID_CAP];
    size_t name_len = 0;
    int sr = wf_get_ay(bus, ap_path, WF_NM_IFACE_AP, "Ssid", name, sizeof(name), &name_len);
    if (sr != 0) {
        /* Too long, missing or unreadable; hidden/empty networks are skipped. */
        return 0;
    }
    if (!wf_ssid_is_usable(name, name_len)) {
        return 0;
    }
    WFNetRecord rec;
    memset(&rec, 0, sizeof(rec));
    rec.ssid_len = (uint32_t)name_len;
    memcpy(rec.ssid, name, name_len);

    char *bssid_text = wf_get_string_dup(bus, ap_path, WF_NM_IFACE_AP, "HwAddress");
    if (bssid_text != NULL) {
        size_t blen = strlen(bssid_text);
        if (blen > 0 && blen < (size_t)WF_BSSID_CAP && wf_bssid_text_valid(bssid_text, blen)) {
            rec.bssid_len = (uint32_t)blen;
            memcpy(rec.bssid, bssid_text, blen);
        }
        free(bssid_text);
    }

    uint8_t strength = 0;
    if (wf_get_uint8(bus, ap_path, WF_NM_IFACE_AP, "Strength", &strength) == 0) {
        rec.rssi = wf_nm_strength_to_dbm(strength);
    } else {
        rec.rssi = 0;
    }

    uint32_t freq = 0;
    uint32_t bitrate = 0;
    int freq_ok = wf_get_uint32(bus, ap_path, WF_NM_IFACE_AP, "Frequency", &freq) == 0;
    int rate_ok = wf_get_uint32(bus, ap_path, WF_NM_IFACE_AP, "MaxBitrate", &bitrate) == 0;
    if (freq_ok && rate_ok) {
        rec.phy = wf_nm_phy_mode(freq, bitrate);
    } else if (freq_ok) {
        rec.phy = wf_nm_phy_mode(freq, 0);
    } else {
        rec.phy = WF_PHY_UNKNOWN;
    }

    uint32_t flags = 0;
    uint32_t wpa = 0;
    uint32_t rsn = 0;
    int flags_ok = wf_get_uint32(bus, ap_path, WF_NM_IFACE_AP, "Flags", &flags) == 0;
    int wpa_ok = wf_get_uint32(bus, ap_path, WF_NM_IFACE_AP, "WpaFlags", &wpa) == 0;
    int rsn_ok = wf_get_uint32(bus, ap_path, WF_NM_IFACE_AP, "RsnFlags", &rsn) == 0;
    if (flags_ok && wpa_ok && rsn_ok) {
        rec.security = wf_nm_security(flags, wpa, rsn);
    } else {
        rec.security = WF_SECURITY_UNKNOWN;
    }

    return wf_records_append(records, &rec);
}

static int wf_request_scan_device(sd_bus *bus, const char *dev_path, sd_bus_error *err) {
    int br = wf_budget_arm(bus);
    if (br < 0) {
        return br;
    }
    sd_bus_message *m = NULL;
    int r = sd_bus_message_new_method_call(bus, &m, WF_NM_SERVICE, dev_path,
                                           WF_NM_IFACE_WIRELESS, "RequestScan");
    if (r < 0) {
        return r;
    }
    r = sd_bus_message_open_container(m, 'a', "{sv}");
    if (r >= 0) {
        r = sd_bus_message_close_container(m);
    }
    sd_bus_message *reply = NULL;
    if (r >= 0) {
        uint64_t timeout_us = wf_call_timeout_us(bus);
        if (timeout_us == 0) {
            r = -ETIMEDOUT;
        } else {
            r = sd_bus_call(bus, m, timeout_us, err, &reply);
        }
    }
    if (reply != NULL) {
        sd_bus_message_unref(reply);
    }
    sd_bus_message_unref(m);
    return r;
}

static int wf_device_has_aps(sd_bus *bus, const char *dev_path) {
    int br = wf_budget_arm(bus);
    if (br < 0) {
        return 0;
    }
    sd_bus_error err = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = NULL;
    int r = sd_bus_call_method(bus, WF_NM_SERVICE, dev_path, WF_NM_IFACE_WIRELESS,
                               "GetAccessPoints", &err, &reply, "");
    sd_bus_error_free(&err);
    if (r < 0) {
        if (reply != NULL) {
            sd_bus_message_unref(reply);
        }
        return 0;
    }
    int has = 0;
    r = sd_bus_message_enter_container(reply, 'a', "o");
    if (r > 0) {
        const char *ap_path = NULL;
        if (sd_bus_message_read(reply, "o", &ap_path) > 0) {
            has = 1;
        }
        (void)sd_bus_message_exit_container(reply);
    }
    sd_bus_message_unref(reply);
    return has;
}

static void wf_scan_worker(WFScanJob *job) {
    int32_t result = WF_SCAN_ERR_SCAN_FAILED;
    uint64_t scan_deadline = wf_now_ms() + WF_SCAN_DEADLINE_MS;
    wf_thread_deadline_ms = scan_deadline;
    sd_bus *bus = wf_bus_open(WF_NM_WORKER_TIMEOUT_US);
    if (bus == NULL) {
        result = WF_SCAN_ERR_NO_INTERFACE;
        goto finish;
    }
    WFDeviceList devs = {0};
    int er = wf_enumerate_wifi(bus, &devs);
    if (er < 0) {
        result = wf_deadline_expired() || wf_timeout_error(er)
                     ? WF_SCAN_ERR_SCAN_FAILED
                     : WF_SCAN_ERR_NO_INTERFACE;
        goto cleanup;
    }
    int32_t idx = wf_primary_device_index(&devs);
    if (idx < 0) {
        result = WF_SCAN_ERR_NO_INTERFACE;
        goto cleanup;
    }
    const WFDevice *dev = &devs.items[idx];
    int enabled = 0;
    int hardware = 0;
    if (wf_read_power(bus, &enabled, &hardware) < 0) {
        result = wf_deadline_expired() ? WF_SCAN_ERR_SCAN_FAILED
                                       : WF_SCAN_ERR_NO_INTERFACE;
        goto cleanup;
    }
    if (!enabled || !hardware) {
        result = WF_SCAN_ERR_POWER_OFF;
        goto cleanup;
    }

    int64_t before = 0;
    int before_ok = wf_get_int64(bus, dev->path, WF_NM_IFACE_WIRELESS, "LastScan", &before) == 0;
    int scanning = 0;
    if (wf_get_bool(bus, dev->path, WF_NM_IFACE_WIRELESS, "Scanning", &scanning) < 0) {
        scanning = 0;
    }
    int fresh_before = 0;
    if (!scanning && before_ok && before >= 0) {
        int64_t boot_now = 0;
        if (wf_boottime_ms64(&boot_now) == 0 && boot_now >= before &&
            boot_now - before <= (int64_t)WF_SCAN_FRESH_MS &&
            wf_device_has_aps(bus, dev->path)) {
            fresh_before = 1;
        }
    }
    if (!fresh_before) {
        sd_bus_error err = SD_BUS_ERROR_NULL;
        int req = wf_request_scan_device(bus, dev->path, &err);
        int denied = req < 0 && wf_error_is_permission(err.name);
        sd_bus_error_free(&err);
        if (denied) {
            result = WF_SCAN_ERR_SCAN_FAILED;
            goto cleanup;
        }
        /* NetworkManager can defer RequestScan while connected (up to about
         * 8 s) before the scan runs. Wait until LastScan changes so we never
         * report stale AP results as a completed scan. Even if RequestScan
         * returned a non-permission error, an in-flight scan may still
         * complete and update LastScan. Every wait uses the one absolute
         * deadline armed when the worker started. */
        uint64_t deadline = scan_deadline;
        int changed = 0;
        for (;;) {
            if (wf_deadline_expired()) {
                break;
            }
            int64_t now = 0;
            if (wf_get_int64(bus, dev->path, WF_NM_IFACE_WIRELESS, "LastScan", &now) == 0) {
                if (before_ok && before >= 0) {
                    if (now >= 0 && now != before) {
                        changed = 1;
                        break;
                    }
                } else if (now >= 0) {
                    changed = 1;
                    break;
                }
            }
            uint64_t current = wf_now_ms();
            if (current >= deadline) {
                break;
            }
            uint64_t left = deadline - current;
            uint32_t sleep_ms = left < 100u ? (uint32_t)left : 100u;
            if (sleep_ms > 0) {
                wf_sleep_ms(sleep_ms);
            }
        }
        if (!changed) {
            result = WF_SCAN_ERR_SCAN_FAILED;
            goto cleanup;
        }
    }

    WFRecordList records = {0};
    int query_ok = 0;
    int mem_failed = 0;
    int timed_out = 0;
    sd_bus_error err = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = NULL;
    if (wf_deadline_expired()) {
        result = WF_SCAN_ERR_SCAN_FAILED;
        goto cleanup;
    }
    int br = wf_budget_arm(bus);
    if (br < 0) {
        result = WF_SCAN_ERR_SCAN_FAILED;
        goto cleanup;
    }
    int r = sd_bus_call_method(bus, WF_NM_SERVICE, dev->path, WF_NM_IFACE_WIRELESS,
                               "GetAccessPoints", &err, &reply, "");
    sd_bus_error_free(&err);
    if (r >= 0) {
        query_ok = 1;
        r = sd_bus_message_enter_container(reply, 'a', "o");
        if (r > 0) {
            const char *ap_path = NULL;
            for (;;) {
                r = sd_bus_message_read(reply, "o", &ap_path);
                if (r <= 0) {
                    break;
                }
                int ar = wf_read_ap_record(bus, ap_path, &records);
                if (ar < 0) {
                    mem_failed = 1;
                    break;
                }
                if (wf_deadline_expired()) {
                    timed_out = 1;
                    break;
                }
            }
            (void)sd_bus_message_exit_container(reply);
        }
    }
    if (reply != NULL) {
        sd_bus_message_unref(reply);
    }

    if (timed_out) {
        wf_records_free(&records);
        result = WF_SCAN_ERR_SCAN_FAILED;
        goto cleanup;
    }

    if (mem_failed) {
        wf_records_free(&records);
        result = WF_SCAN_ERR_NO_MEMORY;
        goto cleanup;
    }
    if (!query_ok) {
        wf_records_free(&records);
        result = WF_SCAN_ERR_SCAN_FAILED;
        goto cleanup;
    }
    job->nets = records.items;
    job->count = (int32_t)records.count;
    result = WF_SCAN_DONE;

cleanup:
    wf_devices_free(&devs);
    wf_bus_close(bus);
finish:
    wf_thread_deadline_ms = 0;
    atomic_store_explicit(&job->state, result, memory_order_release);
}

static void *wf_scan_thread(void *arg) {
    wf_scan_worker((WFScanJob *)arg);
    return NULL;
}

uint64_t wf_scan_start(void) {
    WFScanJob *job = calloc(1, sizeof(WFScanJob));
    if (job == NULL) {
        return 0;
    }
    atomic_init(&job->state, WF_SCAN_PENDING);
    if (pthread_create(&job->thread, NULL, wf_scan_thread, job) != 0) {
        free(job);
        return 0;
    }
    return (uint64_t)(uintptr_t)job;
}

int32_t wf_scan_poll(uint64_t handle) {
    if (handle == 0) {
        return WF_SCAN_ERR_INVALID_HANDLE;
    }
    WFScanJob *job = (WFScanJob *)(uintptr_t)handle;
    return atomic_load_explicit(&job->state, memory_order_acquire);
}

int32_t wf_scan_count(uint64_t handle) {
    if (handle == 0) {
        return 0;
    }
    WFScanJob *job = (WFScanJob *)(uintptr_t)handle;
    if (atomic_load_explicit(&job->state, memory_order_acquire) != WF_SCAN_DONE) {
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
    if (handle == 0 || ssid_len == NULL || bssid_len == NULL || rssi == NULL ||
        phy == NULL || security == NULL) {
        return -1;
    }
    WFScanJob *job = (WFScanJob *)(uintptr_t)handle;
    if (atomic_load_explicit(&job->state, memory_order_acquire) != WF_SCAN_DONE ||
        idx < 0 || idx >= job->count || job->nets == NULL) {
        return -1;
    }
    const WFNetRecord *rec = &job->nets[idx];
    if ((uint64_t)rec->ssid_len > ssid_cap || rec->ssid_len == 0) {
        return -2;
    }
    if (ssid == NULL) {
        return -1;
    }
    memcpy(ssid, rec->ssid, rec->ssid_len);
    *ssid_len = rec->ssid_len;
    if (rec->bssid_len > 0 && (uint64_t)rec->bssid_len <= bssid_cap && bssid != NULL) {
        memcpy(bssid, rec->bssid, rec->bssid_len);
        *bssid_len = rec->bssid_len;
    }
    *rssi = rec->rssi;
    *phy = rec->phy;
    *security = rec->security;
    return 0;
}

void wf_scan_release(uint64_t handle) {
    if (handle == 0) {
        return;
    }
    WFScanJob *job = (WFScanJob *)(uintptr_t)handle;
    (void)pthread_join(job->thread, NULL);
    free(job->nets);
    free(job);
}

/* ------------------------------------------------------------------------- */
/* Saved connections and preferred networks                                   */
/* ------------------------------------------------------------------------- */

typedef struct {
    char *path;
    WFConnSettings conn;
} WFSavedConn;

typedef struct {
    WFSavedConn *items;
    size_t count;
    size_t cap;
} WFSavedConnList;

static void wf_saved_free(WFSavedConnList *list) {
    if (list == NULL) {
        return;
    }
    for (size_t i = 0; i < list->count; i++) {
        free(list->items[i].path);
    }
    free(list->items);
    list->items = NULL;
    list->count = 0;
    list->cap = 0;
}

static int wf_saved_append(WFSavedConnList *list, const char *path, const WFConnSettings *conn) {
    if (list->count == list->cap) {
        size_t next = list->cap == 0 ? 4u : list->cap * 2u;
        if (next < list->cap || next > SIZE_MAX / sizeof(WFSavedConn)) {
            return -ENOMEM;
        }
        WFSavedConn *items = realloc(list->items, next * sizeof(WFSavedConn));
        if (items == NULL) {
            return -ENOMEM;
        }
        list->items = items;
        list->cap = next;
    }
    char *p = strdup(path);
    if (p == NULL) {
        return -ENOMEM;
    }
    list->items[list->count].path = p;
    list->items[list->count].conn = *conn;
    list->count++;
    return 0;
}

/* Parse the a{sa{sv}} reply of Settings.Connection.GetSettings. */
static int wf_parse_settings(sd_bus_message *reply, WFConnSettings *out) {
    memset(out, 0, sizeof(*out));
    int r = sd_bus_message_enter_container(reply, 'a', "{sa{sv}}");
    if (r < 0) {
        return r;
    }
    if (r == 0) {
        return 0;
    }
    for (;;) {
        r = sd_bus_message_enter_container(reply, 'e', "sa{sv}");
        if (r < 0) {
            return r;
        }
        if (r == 0) {
            break;
        }
        const char *setting = NULL;
        r = sd_bus_message_read(reply, "s", &setting);
        if (r < 0) {
            return r;
        }
        if (setting == NULL) {
            setting = "";
        }
        r = sd_bus_message_enter_container(reply, 'a', "{sv}");
        if (r < 0) {
            return r;
        }
        for (;;) {
            r = sd_bus_message_enter_container(reply, 'e', "sv");
            if (r < 0) {
                return r;
            }
            if (r == 0) {
                break;
            }
            const char *key = NULL;
            r = sd_bus_message_read(reply, "s", &key);
            if (r < 0) {
                return r;
            }
            if (key == NULL) {
                key = "";
            }
            char vtype = 0;
            const char *vcontents = NULL;
            r = sd_bus_message_peek_type(reply, &vtype, &vcontents);
            if (r < 0) {
                return r;
            }
            int handled = 0;
            if (vtype == 'v' && vcontents != NULL) {
                if (strcmp(setting, "connection") == 0 && strcmp(key, "type") == 0 &&
                    strcmp(vcontents, "s") == 0) {
                    r = sd_bus_message_enter_container(reply, 'v', "s");
                    if (r < 0) {
                        return r;
                    }
                    const char *value = NULL;
                    r = sd_bus_message_read(reply, "s", &value);
                    if (r < 0) {
                        return r;
                    }
                    out->is_wifi = value != NULL && strcmp(value, "802-11-wireless") == 0;
                    r = sd_bus_message_exit_container(reply);
                    if (r < 0) {
                        return r;
                    }
                    handled = 1;
                } else if (strcmp(setting, "connection") == 0 &&
                           strcmp(key, "interface-name") == 0 &&
                           strcmp(vcontents, "s") == 0) {
                    r = sd_bus_message_enter_container(reply, 'v', "s");
                    if (r < 0) {
                        return r;
                    }
                    const char *value = NULL;
                    r = sd_bus_message_read(reply, "s", &value);
                    if (r < 0) {
                        return r;
                    }
                    if (value != NULL) {
                        size_t len = strlen(value);
                        if (len < sizeof(out->iface)) {
                            memcpy(out->iface, value, len + 1u);
                        } else {
                            out->iface_invalid = 1;
                        }
                    }
                    r = sd_bus_message_exit_container(reply);
                    if (r < 0) {
                        return r;
                    }
                    handled = 1;
                } else if (strcmp(setting, "802-11-wireless") == 0 &&
                           strcmp(key, "mode") == 0 &&
                           strcmp(vcontents, "s") == 0) {
                    r = sd_bus_message_enter_container(reply, 'v', "s");
                    if (r < 0) {
                        return r;
                    }
                    const char *value = NULL;
                    r = sd_bus_message_read(reply, "s", &value);
                    if (r < 0) {
                        return r;
                    }
                    if (value != NULL) {
                        size_t len = strlen(value);
                        if (len < sizeof(out->mode)) {
                            memcpy(out->mode, value, len + 1u);
                        } else {
                            memcpy(out->mode, "invalid", 8u);
                        }
                    }
                    r = sd_bus_message_exit_container(reply);
                    if (r < 0) {
                        return r;
                    }
                    handled = 1;
                } else if (strcmp(setting, "802-11-wireless") == 0 &&
                           strcmp(key, "ssid") == 0 &&
                           strcmp(vcontents, "ay") == 0) {
                    r = sd_bus_message_enter_container(reply, 'v', "ay");
                    if (r < 0) {
                        return r;
                    }
                    const void *ptr = NULL;
                    size_t len = 0;
                    r = sd_bus_message_read_array(reply, 'y', &ptr, &len);
                    if (r < 0) {
                        return r;
                    }
                    out->ssid_len = len;
                    if (len > 0 && len <= sizeof(out->ssid) && ptr != NULL) {
                        memcpy(out->ssid, ptr, len);
                    }
                    r = sd_bus_message_exit_container(reply);
                    if (r < 0) {
                        return r;
                    }
                    handled = 1;
                } else if (strcmp(setting, "802-11-wireless") == 0 &&
                           strcmp(key, "bssid") == 0) {
                    if (strcmp(vcontents, "s") == 0) {
                        r = sd_bus_message_enter_container(reply, 'v', "s");
                        if (r < 0) {
                            return r;
                        }
                        const char *value = NULL;
                        r = sd_bus_message_read(reply, "s", &value);
                        if (r < 0) {
                            return r;
                        }
                        out->bssid_present = 1;
                        out->bssid_valid = value != NULL &&
                            wf_parse_bssid_text(value, out->bssid);
                        r = sd_bus_message_exit_container(reply);
                        if (r < 0) {
                            return r;
                        }
                        handled = 1;
                    } else if (strcmp(vcontents, "ay") == 0) {
                        r = sd_bus_message_enter_container(reply, 'v', "ay");
                        if (r < 0) {
                            return r;
                        }
                        const void *ptr = NULL;
                        size_t len = 0;
                        r = sd_bus_message_read_array(reply, 'y', &ptr, &len);
                        if (r < 0) {
                            return r;
                        }
                        out->bssid_present = 1;
                        if (len == 6u && ptr != NULL) {
                            memcpy(out->bssid, ptr, 6u);
                            out->bssid_valid = 1;
                        }
                        r = sd_bus_message_exit_container(reply);
                        if (r < 0) {
                            return r;
                        }
                        handled = 1;
                    }
                }
            }
            if (!handled) {
                r = sd_bus_message_skip(reply, "v");
                if (r < 0) {
                    return r;
                }
            }
            r = sd_bus_message_exit_container(reply);
            if (r < 0) {
                return r;
            }
        }
        r = sd_bus_message_exit_container(reply);
        if (r < 0) {
            return r;
        }
        r = sd_bus_message_exit_container(reply);
        if (r < 0) {
            return r;
        }
    }
    r = sd_bus_message_exit_container(reply);
    return r < 0 ? r : 0;
}

static int wf_connection_settings(sd_bus *bus, const char *conn_path,
                                  WFConnSettings *out) {
    int br = wf_budget_arm(bus);
    if (br < 0) {
        return br;
    }
    sd_bus_error err = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = NULL;
    int r = sd_bus_call_method(bus, WF_NM_SERVICE, conn_path, WF_NM_IFACE_SETTINGS_CONN,
                               "GetSettings", &err, &reply, "");
    sd_bus_error_free(&err);
    if (r < 0) {
        if (reply != NULL) {
            sd_bus_message_unref(reply);
        }
        return r;
    }
    r = wf_parse_settings(reply, out);
    sd_bus_message_unref(reply);
    return r;
}

static int wf_connection_ssid_from_active(sd_bus *bus, const char *active_path,
                                          uint8_t *ssid, size_t cap, size_t *len) {
    if (len != NULL) {
        *len = 0;
    }
    uint32_t state = 0;
    if (wf_get_uint32(bus, active_path, WF_NM_IFACE_ACTIVE, "State", &state) < 0 ||
        state != WF_NM_ACTIVE_STATE_ACTIVATED) {
        return -1;
    }
    char *conn_path = wf_get_path_dup(bus, active_path, WF_NM_IFACE_ACTIVE, "Connection");
    if (conn_path == NULL || strcmp(conn_path, "/") == 0) {
        free(conn_path);
        return -1;
    }
    WFConnSettings fs;
    int r = wf_connection_settings(bus, conn_path, &fs);
    free(conn_path);
    if (r < 0 || !fs.is_wifi || !wf_ssid_is_usable(fs.ssid, fs.ssid_len)) {
        return -1;
    }
    if (fs.ssid_len > cap || ssid == NULL) {
        return -1;
    }
    memcpy(ssid, fs.ssid, fs.ssid_len);
    if (len != NULL) {
        *len = fs.ssid_len;
    }
    return 0;
}

static int wf_active_connection_ssid(sd_bus *bus, const char *dev_path,
                                     uint8_t *ssid, size_t cap, size_t *len) {
    if (len != NULL) {
        *len = 0;
    }
    char *active_path = wf_get_path_dup(bus, dev_path, WF_NM_IFACE_DEVICE, "ActiveConnection");
    if (active_path == NULL || strcmp(active_path, "/") == 0) {
        free(active_path);
        return -1;
    }
    int r = wf_connection_ssid_from_active(bus, active_path, ssid, cap, len);
    free(active_path);
    return r;
}

typedef struct {
    char *active_path;
    char *conn_path;
} WFDeviceActive;

static void wf_device_active_free(WFDeviceActive *a) {
    if (a == NULL) {
        return;
    }
    free(a->active_path);
    free(a->conn_path);
    a->active_path = NULL;
    a->conn_path = NULL;
}

static int wf_get_device_active_state(sd_bus *bus, const char *dev_path,
                                      WFDeviceActive *out) {
    memset(out, 0, sizeof(*out));
    char *ap = wf_get_path_dup(bus, dev_path, WF_NM_IFACE_DEVICE, "ActiveConnection");
    if (ap == NULL) {
        return -1;
    }
    out->active_path = ap;
    if (strcmp(ap, "/") != 0) {
        char *cp = wf_get_path_dup(bus, ap, WF_NM_IFACE_ACTIVE, "Connection");
        if (cp != NULL && strcmp(cp, "/") != 0) {
            out->conn_path = cp;
        } else {
            free(cp);
        }
    }
    return 0;
}

static int wf_conn_path_matches(const char *path, const char *const *paths,
                                size_t count) {
    if (path == NULL || paths == NULL) {
        return 0;
    }
    for (size_t i = 0; i < count; i++) {
        if (paths[i] != NULL && strcmp(path, paths[i]) == 0) {
            return 1;
        }
    }
    return 0;
}

static int wf_active_path_matches(const char *path, char *const *paths,
                                  size_t count) {
    if (path == NULL || paths == NULL) {
        return 0;
    }
    for (size_t i = 0; i < count; i++) {
        if (paths[i] != NULL && strcmp(path, paths[i]) == 0) {
            return 1;
        }
    }
    return 0;
}

static int wf_active_is_attempt(const WFDeviceActive *a,
                                char *const *attempt_actives,
                                size_t attempt_active_count,
                                const char *const *attempt_conns,
                                size_t attempt_conn_count) {
    if (a->active_path != NULL &&
        wf_active_path_matches(a->active_path, attempt_actives,
                               attempt_active_count)) {
        return 1;
    }
    if (a->conn_path != NULL) {
        return wf_conn_path_matches(a->conn_path, attempt_conns,
                                    attempt_conn_count);
    }
    return 0;
}

static int wf_active_unchanged(const WFDeviceActive *a,
                               const char *base_active, const char *base_conn) {
    if (a->active_path == NULL || base_active == NULL) {
        return 0;
    }
    if (strcmp(a->active_path, base_active) != 0) {
        return 0;
    }
    if (strcmp(base_active, "/") == 0) {
        return 1;
    }
    if (base_conn == NULL) {
        return 1;
    }
    return a->conn_path != NULL && strcmp(a->conn_path, base_conn) == 0;
}

typedef struct {
    uint32_t dev_state;
    uint32_t dev_reason;
    int dev_seen;
    int dev_failed;
    uint32_t dev_failed_reason;
    int dev_user_requested;
    int other_activation_seen;
    uint32_t active_state;
    uint32_t active_reason;
    int active_seen;
    int active_user_disconnected;
    char active_path[WF_PATH_CAP];
    char user_active_path[WF_PATH_CAP];
    char current_active[WF_PATH_CAP];
} WFJoinEvents;

static int wf_join_events_user_disconnected(const WFJoinEvents *ev) {
    if (ev == NULL || !ev->active_user_disconnected ||
        ev->user_active_path[0] == '\0') {
        return 0;
    }
    if (ev->current_active[0] != '\0' &&
        strcmp(ev->user_active_path, ev->current_active) == 0) {
        return 1;
    }
    return 0;
}

static int wf_join_events_user_acted(const WFJoinEvents *ev) {
    if (ev == NULL) {
        return 0;
    }
    return ev->dev_user_requested || wf_join_events_user_disconnected(ev);
}

/* Classify the device's current active connection against the baseline
 * recorded when the adapter was chosen and Whyfy's own attempts.
 * Returns 1 while the baseline, Whyfy's own attempt or no active connection is
 * current, 0 when the user acted (USER_REQUESTED/USER_DISCONNECTED) or another
 * connection took over, or -1 when the active connection could not be read. */
static int wf_join_route_check(sd_bus *bus, const char *dev_path,
                               const char *base_active, const char *base_conn,
                               char *const *attempt_actives,
                               size_t attempt_active_count,
                               const char *const *attempt_conns,
                               size_t attempt_conn_count,
                               WFJoinEvents *ev,
                               WFDeviceActive *act, int *own_out) {
    if (act != NULL) {
        memset(act, 0, sizeof(*act));
    }
    wf_join_events_pump(bus);
    if (wf_join_events_user_acted(ev)) {
        return 0;
    }
    if (wf_get_device_active_state(bus, dev_path, act) != 0) {
        return -1;
    }
    int own = wf_active_is_attempt(act, attempt_actives, attempt_active_count,
                                   attempt_conns, attempt_conn_count);
    if (own_out != NULL) {
        *own_out = own;
    }
    if (wf_active_unchanged(act, base_active, base_conn) || own) {
        return 1;
    }
    /* A transiently empty ActiveConnection is a failed/clearing attempt, not
     * a different connection the user picked. */
    if (act->active_path != NULL && strcmp(act->active_path, "/") == 0) {
        return 1;
    }
    return 0;
}

static int wf_join_check_unchanged(sd_bus *bus, const char *dev_path,
                                   const char *base_active, const char *base_conn,
                                   char *const *attempt_actives,
                                   size_t attempt_active_count,
                                   const char *const *attempt_conns,
                                   size_t attempt_conn_count,
                                   WFJoinEvents *ev) {
    WFDeviceActive act = {0};
    int r = wf_join_route_check(bus, dev_path, base_active, base_conn,
                                attempt_actives, attempt_active_count,
                                attempt_conns, attempt_conn_count, ev, &act,
                                NULL);
    wf_device_active_free(&act);
    return r;
}

static int wf_target_active_now(sd_bus *bus, const char *dev_path,
                                const char *fallback_active_path,
                                const uint8_t *target, size_t target_len) {
    int ap_readable = 0;
    char *ap_path = wf_get_path_dup(bus, dev_path, WF_NM_IFACE_WIRELESS,
                                    "ActiveAccessPoint");
    if (ap_path != NULL && strcmp(ap_path, "/") != 0) {
        uint8_t ap_ssid[WF_SSID_CAP];
        size_t ap_len = 0;
        if (wf_get_ay(bus, ap_path, WF_NM_IFACE_AP, "Ssid", ap_ssid,
                      sizeof(ap_ssid), &ap_len) == 0 && ap_len > 0) {
            ap_readable = 1;
            if (ap_len == target_len &&
                memcmp(ap_ssid, target, target_len) == 0) {
                free(ap_path);
                return 1;
            }
        }
    }
    free(ap_path);
    if (!ap_readable && fallback_active_path != NULL &&
        strcmp(fallback_active_path, "/") != 0) {
        uint8_t active_ssid[WF_SSID_CAP];
        size_t active_len = 0;
        if (wf_connection_ssid_from_active(bus, fallback_active_path, active_ssid,
                                           sizeof(active_ssid), &active_len) == 0 &&
            active_len == target_len &&
            memcmp(active_ssid, target, target_len) == 0) {
            return 1;
        }
    }
    return 0;
}

static int wf_join_on_device_state_changed(sd_bus_message *m, void *userdata,
                                           sd_bus_error *ret_error) {
    (void)ret_error;
    WFJoinEvents *ev = (WFJoinEvents *)userdata;
    uint32_t new_state = 0;
    uint32_t old_state = 0;
    uint32_t reason = 0;
    if (ev != NULL &&
        sd_bus_message_read(m, "uuu", &new_state, &old_state, &reason) >= 0) {
        ev->dev_state = new_state;
        ev->dev_reason = reason;
        ev->dev_seen = 1;
        if (new_state == WF_NM_DEVICE_STATE_FAILED) {
            ev->dev_failed = 1;
            ev->dev_failed_reason = reason;
        }
        if (reason == WF_NM_DEVICE_REASON_USER_REQUESTED) {
            ev->dev_user_requested = 1;
        }
        /* Our own ActivateConnection first deactivates a connected previous
         * network with NEW_ACTIVATION from ACTIVATED. A later NEW_ACTIVATION
         * from an activating state means another connection request replaced
         * this attempt while it was still running. */
        if (new_state == WF_NM_DEVICE_STATE_DEACTIVATING &&
            old_state != WF_NM_DEVICE_STATE_ACTIVATED &&
            ev->current_active[0] != '\0' &&
            reason == WF_NM_DEVICE_REASON_NEW_ACTIVATION) {
            ev->other_activation_seen = 1;
        }
    }
    return 0;
}

static int wf_join_on_active_state_changed(sd_bus_message *m, void *userdata,
                                           sd_bus_error *ret_error) {
    (void)ret_error;
    WFJoinEvents *ev = (WFJoinEvents *)userdata;
    uint32_t state = 0;
    uint32_t reason = 0;
    if (ev != NULL && sd_bus_message_read(m, "uu", &state, &reason) >= 0) {
        const char *path = sd_bus_message_get_path(m);
        ev->active_state = state;
        ev->active_reason = reason;
        ev->active_seen = 1;
        if (path != NULL) {
            wf_copy_text(ev->active_path, sizeof(ev->active_path), path);
        }
        if (reason == WF_NM_ACTIVE_REASON_USER_DISCONNECTED) {
            ev->active_user_disconnected = 1;
            wf_copy_text(ev->user_active_path, sizeof(ev->user_active_path),
                         path != NULL ? path : "");
        }
    }
    return 0;
}

static int wf_join_events_attach(sd_bus *bus, const char *dev_path,
                                 WFJoinEvents *ev) {
    char rule[512];
    int n = snprintf(rule, sizeof(rule),
                     "type='signal',sender='%s',path='%s',interface='%s',"
                     "member='StateChanged'",
                     WF_NM_SERVICE, dev_path, WF_NM_IFACE_DEVICE);
    if (n <= 0 || (size_t)n >= sizeof(rule)) {
        return -EINVAL;
    }
    int r = sd_bus_add_match(bus, NULL, rule,
                             wf_join_on_device_state_changed, ev);
    if (r < 0) {
        return r;
    }
    r = sd_bus_add_match(
        bus, NULL,
        "type='signal',sender='org.freedesktop.NetworkManager',"
        "interface='org.freedesktop.NetworkManager.Connection.Active',"
        "member='StateChanged'",
        wf_join_on_active_state_changed, ev);
    if (r < 0) {
        return r;
    }
    (void)sd_bus_flush(bus);
    return 0;
}

static void wf_join_events_pump(sd_bus *bus) {
    if (bus == NULL) {
        return;
    }
    for (int i = 0; i < 64; i++) {
        int r = sd_bus_process(bus, NULL);
        if (r <= 0) {
            break;
        }
    }
}

static int wf_join_events_user_acted_now(sd_bus *bus, const char *dev_path,
                                         WFJoinEvents *ev) {
    wf_join_events_pump(bus);
    if (wf_join_events_user_acted(ev)) {
        return 1;
    }
    uint32_t state = 0;
    uint32_t dev_reason = 0;
    if (wf_get_device_state_reason(bus, dev_path, &state, &dev_reason) == 0 &&
        dev_reason == WF_NM_DEVICE_REASON_USER_REQUESTED) {
        return 1;
    }
    return 0;
}

static void wf_rollback_previous(sd_bus *bus, const char *dev_path,
                                 const char *prev_conn_path,
                                 const char *base_active, const char *base_conn,
                                 char *const *attempt_actives,
                                 size_t attempt_active_count,
                                 const char *const *attempt_conns,
                                 size_t attempt_conn_count,
                                 WFJoinEvents *events) {
    if (bus == NULL || dev_path == NULL || prev_conn_path == NULL) {
        return;
    }
    uint32_t dstate_now = 0;
    if (wf_get_uint32(bus, dev_path, WF_NM_IFACE_DEVICE, "State", &dstate_now) < 0) {
        /* Unknown state is not user evidence; still try to restore the old
         * network unless the active connection check below says otherwise. */
        dstate_now = 0;
    }
    WFDeviceActive act = {0};
    if (wf_get_device_active_state(bus, dev_path, &act) != 0) {
        wf_device_active_free(&act);
        return;
    }
    int unchanged = wf_active_unchanged(&act, base_active, base_conn);
    int own = wf_active_is_attempt(&act, attempt_actives, attempt_active_count,
                                   attempt_conns, attempt_conn_count);
    int prev_conn_active = act.conn_path != NULL &&
                           strcmp(act.conn_path, prev_conn_path) == 0;
    int no_active = act.active_path != NULL &&
                    strcmp(act.active_path, "/") == 0;
    int allowed = 0;
    if (unchanged) {
        /* The recorded previous connection is still active. */
        allowed = 0;
    } else if (prev_conn_active && !own) {
        /* The user returned to the previous network (new active object). */
        allowed = 0;
    } else if (!no_active && !own) {
        /* Another connection took over: leave it alone. */
        allowed = 0;
    } else {
        int user_acted = wf_join_events_user_acted_now(bus, dev_path, events);
        allowed = wf_rollback_allowed(dstate_now, own, 0, user_acted);
    }
    wf_device_active_free(&act);
    if (!allowed) {
        return;
    }
    sd_bus_error err = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = NULL;
    int r = sd_bus_call_method(bus, WF_NM_SERVICE, WF_NM_PATH, WF_NM_IFACE,
                               "ActivateConnection", &err, &reply, "ooo",
                               prev_conn_path, dev_path, "/");
    sd_bus_error_free(&err);
    if (r < 0) {
        if (reply != NULL) {
            sd_bus_message_unref(reply);
        }
        return;
    }
    const char *active = NULL;
    r = reply != NULL ? sd_bus_message_read(reply, "o", &active) : -EIO;
    char *rollback_path = (r >= 0 && active != NULL) ? strdup(active) : NULL;
    if (reply != NULL) {
        sd_bus_message_unref(reply);
    }
    if (rollback_path == NULL) {
        return;
    }
    if (events != NULL) {
        wf_copy_text(events->current_active, sizeof(events->current_active),
                     rollback_path);
    }
    uint64_t deadline = wf_now_ms() + WF_ROLLBACK_TIMEOUT_MS;
    while (wf_now_ms() < deadline) {
        if (wf_join_events_user_acted_now(bus, dev_path, events)) {
            break;
        }
        uint32_t astate = 0;
        uint32_t dstate = 0;
        int ar = wf_get_uint32(bus, rollback_path, WF_NM_IFACE_ACTIVE, "State",
                               &astate);
        int dr = wf_get_uint32(bus, dev_path, WF_NM_IFACE_DEVICE, "State",
                               &dstate);
        WFDeviceActive cur = {0};
        if (wf_get_device_active_state(bus, dev_path, &cur) != 0) {
            wf_device_active_free(&cur);
            break;
        }
        int still_rollback = cur.active_path != NULL &&
                             strcmp(cur.active_path, rollback_path) == 0;
        if (still_rollback) {
            if (ar == 0 && dr == 0 && astate == WF_NM_ACTIVE_STATE_ACTIVATED &&
                dstate == WF_NM_DEVICE_STATE_ACTIVATED) {
                wf_device_active_free(&cur);
                break;
            }
            if (dr == 0 && dstate == WF_NM_DEVICE_STATE_FAILED) {
                wf_device_active_free(&cur);
                break;
            }
            if ((ar == 0 && (astate == WF_NM_ACTIVE_STATE_DEACTIVATING ||
                             astate == WF_NM_ACTIVE_STATE_DEACTIVATED)) &&
                (dr == 0 && (dstate == WF_NM_DEVICE_STATE_DISCONNECTED ||
                             dstate == WF_NM_DEVICE_STATE_FAILED))) {
                wf_device_active_free(&cur);
                break;
            }
        } else {
            int old_restored =
                (base_active != NULL && cur.active_path != NULL &&
                 strcmp(cur.active_path, base_active) == 0) ||
                (cur.conn_path != NULL &&
                 strcmp(cur.conn_path, prev_conn_path) == 0);
            if (old_restored) {
                wf_device_active_free(&cur);
                break;
            }
            if (cur.active_path != NULL &&
                strcmp(cur.active_path, "/") == 0) {
                if ((ar == 0 && astate == WF_NM_ACTIVE_STATE_DEACTIVATED) ||
                    (dr == 0 && (dstate == WF_NM_DEVICE_STATE_DISCONNECTED ||
                                 dstate == WF_NM_DEVICE_STATE_FAILED))) {
                    wf_device_active_free(&cur);
                    break;
                }
            } else {
                /* Another connection took over during rollback. */
                wf_device_active_free(&cur);
                break;
            }
        }
        wf_device_active_free(&cur);
        uint64_t now = wf_now_ms();
        if (now >= deadline) {
            break;
        }
        uint64_t left = deadline - now;
        wf_sleep_ms(left < 100u ? (uint32_t)left : 100u);
    }
    free(rollback_path);
}

static int wf_list_connection_paths(sd_bus *bus, sd_bus_message **out_reply) {
    int br = wf_budget_arm(bus);
    if (br < 0) {
        return br;
    }
    sd_bus_error err = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = NULL;
    int r = sd_bus_call_method(bus, WF_NM_SERVICE, WF_NM_PATH_SETTINGS, WF_NM_IFACE_SETTINGS,
                               "ListConnections", &err, &reply, "");
    sd_bus_error_free(&err);
    if (r < 0) {
        if (reply != NULL) {
            sd_bus_message_unref(reply);
        }
        return r;
    }
    *out_reply = reply;
    return 0;
}

static int wf_find_saved_for_ssid(sd_bus *bus, const uint8_t *ssid, size_t len,
                                  const char *selected_iface, WFSavedConnList *out) {
    sd_bus_message *reply = NULL;
    int r = wf_list_connection_paths(bus, &reply);
    if (r < 0) {
        return r;
    }
    r = sd_bus_message_enter_container(reply, 'a', "o");
    if (r < 0) {
        sd_bus_message_unref(reply);
        return r;
    }
    int rc = 0;
    if (r > 0) {
        const char *path = NULL;
        for (;;) {
            int rr = sd_bus_message_read(reply, "o", &path);
            if (rr < 0) {
                rc = rr;
                break;
            }
            if (rr == 0) {
                break;
            }
            WFConnSettings fs;
            int sr = wf_connection_settings(bus, path, &fs);
            if (sr < 0) {
                continue;
            }
            if (!fs.is_wifi || fs.ssid_len != len || fs.ssid_len == 0) {
                continue;
            }
            if (memcmp(fs.ssid, ssid, len) != 0) {
                continue;
            }
            if (!wf_wifi_mode_is_client(fs.mode) || fs.iface_invalid) {
                continue;
            }
            if (fs.iface[0] != '\0' &&
                (selected_iface == NULL || selected_iface[0] == '\0' ||
                 strcmp(fs.iface, selected_iface) != 0)) {
                continue;
            }
            int ar = wf_saved_append(out, path, &fs);
            if (ar < 0) {
                rc = ar;
                break;
            }
        }
        (void)sd_bus_message_exit_container(reply);
    }
    sd_bus_message_unref(reply);
    return rc;
}

int32_t wf_preferred_refresh(void) {
    wf_snapshot_ensure_started();
    pthread_mutex_lock(&g_snap_mutex);
    int want = ++g_refresh_request_gen;
    pthread_cond_broadcast(&g_snap_cond);
    uint64_t deadline = wf_now_ms() + WF_PREFERRED_WAIT_MS;
    wf_wake_snapshot_thread();
    while (g_refresh_completed_gen < want) {
        uint64_t now = wf_now_ms();
        if (now >= deadline) {
            break;
        }
        struct timespec ts = wf_realtime_after_ms(deadline - now);
        int cr = pthread_cond_timedwait(&g_snap_cond, &g_snap_mutex, &ts);
        if (cr == ETIMEDOUT) {
            break;
        }
    }
    wf_snapshot_check_stale_locked(&g_snap);
    int32_t rc = (!g_snap.stale && g_snap.saved_valid)
                     ? (int32_t)g_snap.saved_count
                     : -1;
    pthread_mutex_unlock(&g_snap_mutex);
    return rc;
}

int32_t wf_preferred_count(void) {
    pthread_mutex_lock(&g_snap_mutex);
    wf_snapshot_check_stale_locked(&g_snap);
    int32_t count = (!g_snap.stale && g_snap.saved_valid)
                        ? (int32_t)g_snap.saved_count
                        : 0;
    pthread_mutex_unlock(&g_snap_mutex);
    return count;
}

int32_t wf_preferred_at(int32_t idx, uint8_t *out, uint64_t cap, uint64_t *out_len) {
    if (out_len != NULL) {
        *out_len = 0;
    }
    if (out_len == NULL || idx < 0) {
        return -1;
    }
    pthread_mutex_lock(&g_snap_mutex);
    wf_snapshot_check_stale_locked(&g_snap);
    if (g_snap.stale || !g_snap.saved_valid || (size_t)idx >= g_snap.saved_count) {
        pthread_mutex_unlock(&g_snap_mutex);
        return -1;
    }
    size_t len = g_snap.saved_len[idx];
    *out_len = (uint64_t)len;
    if ((uint64_t)len > cap) {
        pthread_mutex_unlock(&g_snap_mutex);
        return -1;
    }
    if (len > 0) {
        if (out == NULL) {
            pthread_mutex_unlock(&g_snap_mutex);
            return -1;
        }
        memcpy(out, g_snap.saved[idx], len);
    }
    pthread_mutex_unlock(&g_snap_mutex);
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Async join (saved connections only)                                        */
/* ------------------------------------------------------------------------- */

typedef struct {
    pthread_t thread;
    _Atomic int32_t state;
    int32_t detail;
    uint8_t ssid[WF_SSID_CAP];
    uint32_t ssid_len;
} WFJoinJob;

static void wf_sleep_ms(uint32_t ms) {
    uint32_t whole = ms / 1000u;
    long nsec = (long)(ms % 1000u) * 1000000L;
    struct timespec ts;
    ts.tv_sec = (time_t)whole;
    ts.tv_nsec = nsec;
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
    }
}

typedef struct {
    uint8_t bytes[6];
} WFBssid;

typedef struct {
    WFBssid *items;
    size_t count;
    size_t cap;
} WFBssidList;

static void wf_bssid_list_free(WFBssidList *list) {
    free(list->items);
    list->items = NULL;
    list->count = 0;
    list->cap = 0;
}

static int wf_bssid_list_add(WFBssidList *list, const uint8_t bssid[6]) {
    for (size_t i = 0; i < list->count; i++) {
        if (memcmp(list->items[i].bytes, bssid, 6u) == 0) {
            return 0;
        }
    }
    if (list->count == list->cap) {
        size_t next = list->cap == 0 ? 4u : list->cap * 2u;
        if (next < list->cap || next > SIZE_MAX / sizeof(WFBssid)) {
            return -ENOMEM;
        }
        WFBssid *items = realloc(list->items, next * sizeof(WFBssid));
        if (items == NULL) {
            return -ENOMEM;
        }
        list->items = items;
        list->cap = next;
    }
    memcpy(list->items[list->count].bytes, bssid, 6u);
    list->count++;
    return 0;
}

/* Find the target SSID in the selected device's AP list and collect the
 * matching BSSIDs. Returns 1 found, 0 not found, or a negative sd-bus error. */
static int wf_find_target_ap(sd_bus *bus, const char *dev_path,
                             const uint8_t *ssid, size_t len,
                             WFBssidList *bssids) {
    int br = wf_budget_arm(bus);
    if (br < 0) {
        return br;
    }
    sd_bus_error err = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = NULL;
    int r = sd_bus_call_method(bus, WF_NM_SERVICE, dev_path, WF_NM_IFACE_WIRELESS,
                               "GetAccessPoints", &err, &reply, "");
    sd_bus_error_free(&err);
    if (r < 0) {
        if (reply != NULL) {
            sd_bus_message_unref(reply);
        }
        return r;
    }
    r = sd_bus_message_enter_container(reply, 'a', "o");
    if (r < 0) {
        sd_bus_message_unref(reply);
        return r;
    }
    int found = 0;
    int rc = 0;
    if (r > 0) {
        const char *ap_path = NULL;
        for (;;) {
            r = sd_bus_message_read(reply, "o", &ap_path);
            if (r < 0) {
                rc = r;
                break;
            }
            if (r == 0) {
                break;
            }
            uint8_t ap_ssid[WF_SSID_CAP];
            size_t ap_len = 0;
            if (wf_get_ay(bus, ap_path, WF_NM_IFACE_AP, "Ssid", ap_ssid,
                          sizeof(ap_ssid), &ap_len) != 0) {
                continue;
            }
            if (ap_len != len || memcmp(ap_ssid, ssid, len) != 0) {
                continue;
            }
            found = 1;
            char *hw = wf_get_string_dup(bus, ap_path, WF_NM_IFACE_AP, "HwAddress");
            if (hw != NULL) {
                uint8_t parsed[6];
                if (wf_parse_bssid_text(hw, parsed) && bssids != NULL) {
                    if (wf_bssid_list_add(bssids, parsed) < 0) {
                        rc = -ENOMEM;
                    }
                }
                free(hw);
            }
        }
        (void)sd_bus_message_exit_container(reply);
    }
    sd_bus_message_unref(reply);
    if (rc < 0) {
        return rc;
    }
    return found ? 1 : 0;
}

static int wf_get_device_state_reason(sd_bus *bus, const char *dev_path,
                                      uint32_t *state_out, uint32_t *reason_out) {
    int br = wf_budget_arm(bus);
    if (br < 0) {
        return br;
    }
    sd_bus_error err = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = NULL;
    int r = sd_bus_get_property(bus, WF_NM_SERVICE, dev_path, WF_NM_IFACE_DEVICE,
                                "StateReason", &err, &reply, "(uu)");
    sd_bus_error_free(&err);
    if (r < 0 || reply == NULL) {
        if (reply != NULL) {
            sd_bus_message_unref(reply);
        }
        return r < 0 ? r : -EIO;
    }
    r = sd_bus_message_enter_container(reply, 'r', "uu");
    uint32_t state = 0;
    uint32_t why = 0;
    if (r >= 0) {
        r = sd_bus_message_read(reply, "uu", &state, &why);
        if (r >= 0) {
            (void)sd_bus_message_exit_container(reply);
        }
    }
    sd_bus_message_unref(reply);
    if (r < 0) {
        return r;
    }
    if (state_out != NULL) {
        *state_out = state;
    }
    if (reason_out != NULL) {
        *reason_out = why;
    }
    return 0;
}

static void wf_join_finish(WFJoinJob *job, int32_t state, int32_t detail) {
    job->detail = detail;
    atomic_store_explicit(&job->state, state, memory_order_release);
}

static void wf_join_worker(WFJoinJob *job) {
    const uint8_t *target = job->ssid;
    size_t target_len = job->ssid_len;
    if (target_len == 0 || target_len >= (size_t)WF_SSID_CAP ||
        wf_is_redacted(target, target_len) || !wf_utf8_valid(target, target_len)) {
        wf_join_finish(job, WF_JOIN_ERR_NO_INTERFACE, 0);
        return;
    }
    sd_bus *bus = wf_bus_open(WF_NM_WORKER_TIMEOUT_US);
    if (bus == NULL) {
        wf_join_finish(job, WF_JOIN_ERR_NO_INTERFACE, 0);
        return;
    }
    WFDeviceList devs = {0};
    WFSavedConnList saved = {0};
    WFBssidList target_bssids = {0};
    size_t *candidates = NULL;
    const char **attempt_conns = NULL;
    size_t attempt_count = 0;
    char **attempt_actives = NULL;
    size_t attempt_active_count = 0;
    char *active_path = NULL;
    char *prev_conn_path = NULL;
    WFDeviceActive baseline;
    memset(&baseline, 0, sizeof(baseline));
    WFJoinEvents events;
    memset(&events, 0, sizeof(events));
    int activation_attempted = 0;
    const WFDevice *dev = NULL;
    int32_t result = WF_JOIN_ERR_NOT_CONNECTED;
    int32_t detail = 0;
    int enabled = 0;
    int hardware = 0;

    int r = wf_enumerate_wifi(bus, &devs);
    if (r < 0) {
        result = wf_timeout_error(r) ? WF_JOIN_ERR_ACCEPTED_NO_CONNECT
                                     : WF_JOIN_ERR_NO_INTERFACE;
        detail = r;
        goto cleanup;
    }
    int32_t idx = wf_primary_device_index(&devs);
    if (idx < 0) {
        result = WF_JOIN_ERR_NO_INTERFACE;
        goto cleanup;
    }
    dev = &devs.items[idx];
    if (wf_get_device_active_state(bus, dev->path, &baseline) != 0) {
        result = WF_JOIN_ERR_ACCEPTED_NO_CONNECT;
        detail = -1;
        goto cleanup;
    }
    if (baseline.conn_path != NULL) {
        prev_conn_path = strdup(baseline.conn_path);
        if (prev_conn_path == NULL) {
            result = WF_LINUX_JOIN_ERR_INTERNAL;
            goto cleanup;
        }
    }
    if (baseline.active_path != NULL && strcmp(baseline.active_path, "/") != 0) {
        wf_copy_text(events.current_active, sizeof(events.current_active),
                     baseline.active_path);
    }
    (void)wf_join_events_attach(bus, dev->path, &events);
    r = wf_read_power(bus, &enabled, &hardware);
    if (r < 0) {
        result = wf_timeout_error(r) ? WF_JOIN_ERR_ACCEPTED_NO_CONNECT
                                     : WF_JOIN_ERR_NO_INTERFACE;
        detail = r;
        goto cleanup;
    }
    if (!enabled || !hardware) {
        result = WF_JOIN_ERR_POWER_OFF;
        goto cleanup;
    }
    int base_check = wf_join_check_unchanged(
        bus, dev->path, baseline.active_path, baseline.conn_path,
        NULL, 0, NULL, 0, &events);
    if (base_check < 0) {
        result = WF_JOIN_ERR_ACCEPTED_NO_CONNECT;
        detail = -1;
        goto cleanup;
    }
    if (base_check == 0) {
        result = WF_JOIN_ERR_NOT_CONNECTED;
        detail = 0;
        goto cleanup;
    }

    int sr = wf_find_saved_for_ssid(bus, target, target_len, dev->iface, &saved);
    if (sr < 0) {
        result = wf_timeout_error(sr) ? WF_JOIN_ERR_ACCEPTED_NO_CONNECT
                                      : WF_JOIN_ERR_NO_INTERFACE;
        detail = sr;
        goto cleanup;
    }
    if (saved.count == 0) {
        /* Whyfy never invents credentials or creates profiles. */
        result = WF_JOIN_ERR_REJECTED;
        detail = 0;
        goto cleanup;
    }
    attempt_conns = calloc(saved.count, sizeof(*attempt_conns));
    attempt_actives = calloc(saved.count, sizeof(*attempt_actives));
    if (attempt_conns == NULL || attempt_actives == NULL) {
        result = WF_LINUX_JOIN_ERR_INTERNAL;
        goto cleanup;
    }

    int tr = wf_find_target_ap(bus, dev->path, target, target_len, &target_bssids);
    if (tr < 0) {
        result = wf_timeout_error(tr) ? WF_JOIN_ERR_ACCEPTED_NO_CONNECT
                                      : WF_JOIN_ERR_NOT_CONNECTED;
        detail = tr;
        goto cleanup;
    }
    if (tr == 0) {
        /* Not visible yet: ask the selected device to scan and wait briefly. */
        sd_bus_error scan_err = SD_BUS_ERROR_NULL;
        (void)wf_request_scan_device(bus, dev->path, &scan_err);
        sd_bus_error_free(&scan_err);
        uint64_t deadline = wf_now_ms() + WF_JOIN_SCAN_WAIT_MS;
        for (;;) {
            int pc = wf_join_check_unchanged(
                bus, dev->path, baseline.active_path, baseline.conn_path,
                attempt_actives, attempt_active_count, attempt_conns, attempt_count,
                &events);
            if (pc < 0) {
                result = WF_JOIN_ERR_ACCEPTED_NO_CONNECT;
                detail = -1;
                goto cleanup;
            }
            if (pc == 0) {
                result = WF_JOIN_ERR_NOT_CONNECTED;
                detail = 0;
                goto cleanup;
            }
            if (wf_read_power(bus, &enabled, &hardware) == 0 && (!enabled || !hardware)) {
                result = WF_JOIN_ERR_POWER_OFF;
                goto cleanup;
            }
            tr = wf_find_target_ap(bus, dev->path, target, target_len, &target_bssids);
            if (tr > 0) {
                break;
            }
            if (wf_now_ms() >= deadline) {
                result = WF_JOIN_ERR_NOT_IN_SCAN;
                detail = tr < 0 ? tr : 0;
                goto cleanup;
            }
            wf_sleep_ms(200u);
        }
    }

    candidates = calloc(saved.count, sizeof(size_t));
    if (candidates == NULL) {
        result = WF_LINUX_JOIN_ERR_INTERNAL;
        goto cleanup;
    }
    size_t candidate_count = 0;
    for (size_t i = 0; i < saved.count; i++) {
        const WFConnSettings *conn = &saved.items[i].conn;
        if (!conn->is_wifi || !wf_wifi_mode_is_client(conn->mode) ||
            conn->iface_invalid) {
            continue;
        }
        if (conn->iface[0] != '\0' && strcmp(conn->iface, dev->iface) != 0) {
            continue;
        }
        if (conn->bssid_present) {
            if (!conn->bssid_valid) {
                continue;
            }
            int bssid_ok = 0;
            for (size_t b = 0; b < target_bssids.count; b++) {
                if (memcmp(target_bssids.items[b].bytes, conn->bssid, 6u) == 0) {
                    bssid_ok = 1;
                    break;
                }
            }
            if (!bssid_ok) {
                continue;
            }
        }
        candidates[candidate_count++] = i;
    }
    if (candidate_count == 0) {
        result = WF_JOIN_ERR_REJECTED;
        detail = 0;
        goto cleanup;
    }

    int32_t last_result = WF_JOIN_ERR_REJECTED;
    int32_t last_detail = 0;
    int stop_candidates = 0;
    for (size_t ci = 0; ci < candidate_count && !stop_candidates; ci++) {
        const char *conn_path = saved.items[candidates[ci]].path;
        int route = wf_join_check_unchanged(
            bus, dev->path, baseline.active_path, baseline.conn_path,
            attempt_actives, attempt_active_count, attempt_conns, attempt_count,
            &events);
        if (route < 0) {
            last_result = WF_JOIN_ERR_ACCEPTED_NO_CONNECT;
            last_detail = -1;
            stop_candidates = 1;
            break;
        }
        if (route == 0) {
            /* The user selected something else before ActivateConnection. */
            last_result = WF_JOIN_ERR_NOT_CONNECTED;
            last_detail = 0;
            stop_candidates = 1;
            break;
        }
        if (attempt_count < saved.count) {
            attempt_conns[attempt_count++] = conn_path;
        }
        free(active_path);
        active_path = NULL;
        activation_attempted = 1;
        events.dev_failed = 0;
        events.dev_failed_reason = 0;
        events.other_activation_seen = 0;
        events.current_active[0] = '\0';

        sd_bus_error err = SD_BUS_ERROR_NULL;
        sd_bus_message *reply = NULL;
        int r = sd_bus_call_method(bus, WF_NM_SERVICE, WF_NM_PATH, WF_NM_IFACE,
                                   "ActivateConnection", &err, &reply, "ooo",
                                   conn_path, dev->path, "/");
        if (r < 0) {
            int eno = sd_bus_error_is_set(&err) ? sd_bus_error_get_errno(&err) : r;
            if (r == -ETIMEDOUT || r == -EAGAIN || eno == ETIMEDOUT) {
                last_result = WF_JOIN_ERR_ACCEPTED_NO_CONNECT;
                stop_candidates = 1;
            } else if (wf_error_is_permission(err.name)) {
                last_result = WF_JOIN_ERR_REJECTED;
            } else if (r == -ENOTCONN || r == -ECONNREFUSED || r == -EPIPE ||
                       r == -EHOSTDOWN ||
                       (err.name != NULL && (strstr(err.name, "ServiceUnknown") != NULL ||
                                             strstr(err.name, "NoReply") != NULL))) {
                last_result = WF_JOIN_ERR_NO_INTERFACE;
                stop_candidates = 1;
            } else {
                last_result = WF_JOIN_ERR_REJECTED;
            }
            last_detail = eno != 0 ? eno : r;
            sd_bus_error_free(&err);
            if (reply != NULL) {
                sd_bus_message_unref(reply);
            }
            continue;
        }
        sd_bus_error_free(&err);
        const char *active = NULL;
        r = reply != NULL ? sd_bus_message_read(reply, "o", &active) : -EIO;
        if (r < 0 || active == NULL) {
            last_result = WF_JOIN_ERR_REJECTED;
            last_detail = r;
            if (reply != NULL) {
                sd_bus_message_unref(reply);
            }
            continue;
        }
        active_path = strdup(active);
        sd_bus_message_unref(reply);
        if (active_path == NULL) {
            last_result = WF_LINUX_JOIN_ERR_INTERNAL;
            stop_candidates = 1;
            continue;
        }
        wf_copy_text(events.current_active, sizeof(events.current_active),
                     active_path);
        if (attempt_active_count < saved.count) {
            char *copy = strdup(active_path);
            if (copy == NULL) {
                last_result = WF_LINUX_JOIN_ERR_INTERNAL;
                stop_candidates = 1;
                continue;
            }
            attempt_actives[attempt_active_count++] = copy;
        }

        uint64_t deadline = wf_now_ms() + WF_JOIN_TIMEOUT_MS;
        for (;;) {
            int pr = wf_read_power(bus, &enabled, &hardware);
            if (pr != 0) {
                last_result = wf_timeout_error(pr) ? WF_JOIN_ERR_ACCEPTED_NO_CONNECT
                                                   : WF_JOIN_ERR_NOT_CONNECTED;
                last_detail = pr;
                if (last_result == WF_JOIN_ERR_ACCEPTED_NO_CONNECT) {
                    stop_candidates = 1;
                }
                break;
            }
            if (!enabled || !hardware) {
                last_result = WF_JOIN_ERR_POWER_OFF;
                stop_candidates = 1;
                break;
            }
            WFDeviceActive dact = {0};
            int own = 0;
            int route_ok = wf_join_route_check(
                bus, dev->path, baseline.active_path, baseline.conn_path,
                attempt_actives, attempt_active_count, attempt_conns, attempt_count,
                &events, &dact, &own);
            if (route_ok < 0) {
                wf_device_active_free(&dact);
                if (!wf_device_path_present(bus, dev->path)) {
                    last_result = WF_JOIN_ERR_NO_INTERFACE;
                    last_detail = -1;
                    stop_candidates = 1;
                    break;
                }
                last_result = WF_JOIN_ERR_ACCEPTED_NO_CONNECT;
                last_detail = -1;
                stop_candidates = 1;
                break;
            }
            if (route_ok == 0) {
                /* The user acted or another connection took over while this
                 * join was pending: stop immediately and leave it alone. */
                wf_device_active_free(&dact);
                last_result = WF_JOIN_ERR_NOT_CONNECTED;
                last_detail = 0;
                stop_candidates = 1;
                break;
            }
            if (events.other_activation_seen && own &&
                dact.active_path != NULL &&
                strcmp(dact.active_path, "/") != 0 &&
                strcmp(dact.active_path, events.current_active) == 0) {
                /* Our own attempt is active now; a NEW_ACTIVATION seen while
                 * a previous activation was being torn down was not a user
                 * replacement of this attempt. */
                events.other_activation_seen = 0;
                events.dev_failed = 0;
                events.dev_failed_reason = 0;
            }
            if (events.other_activation_seen) {
                int adopted = 0;
                if (own && dact.active_path != NULL &&
                    strcmp(dact.active_path, "/") != 0 &&
                    strcmp(dact.active_path, events.current_active) != 0) {
                    /* The user asked for the same target again; follow that
                     * new activation instead of reporting the old one. */
                    char *new_active = strdup(dact.active_path);
                    char *new_attempt = NULL;
                    if (new_active == NULL ||
                        (attempt_active_count < saved.count &&
                         (new_attempt = strdup(dact.active_path)) == NULL)) {
                        free(new_active);
                        wf_device_active_free(&dact);
                        last_result = WF_LINUX_JOIN_ERR_INTERNAL;
                        last_detail = 0;
                        stop_candidates = 1;
                        break;
                    }
                    free(active_path);
                    active_path = new_active;
                    if (new_attempt != NULL) {
                        attempt_actives[attempt_active_count++] = new_attempt;
                    }
                    wf_copy_text(events.current_active, sizeof(events.current_active),
                                 dact.active_path);
                    events.dev_failed = 0;
                    events.dev_failed_reason = 0;
                    events.other_activation_seen = 0;
                    adopted = 1;
                }
                if (!adopted) {
                    wf_device_active_free(&dact);
                    if (wf_now_ms() >= deadline) {
                        last_result = WF_JOIN_ERR_ACCEPTED_NO_CONNECT;
                        last_detail = 0;
                        stop_candidates = 1;
                        break;
                    }
                    wf_sleep_ms(150u);
                    continue;
                }
            }
            uint32_t dstate = 0;
            int dr = wf_get_uint32(bus, dev->path, WF_NM_IFACE_DEVICE, "State", &dstate);
            if (dr < 0) {
                wf_device_active_free(&dact);
                if (!wf_timeout_error(dr) && !wf_device_path_present(bus, dev->path)) {
                    last_result = WF_JOIN_ERR_NO_INTERFACE;
                    last_detail = -1;
                    stop_candidates = 1;
                    break;
                }
                last_result = wf_timeout_error(dr) ? WF_JOIN_ERR_ACCEPTED_NO_CONNECT
                                                   : WF_JOIN_ERR_NOT_CONNECTED;
                if (last_result == WF_JOIN_ERR_ACCEPTED_NO_CONNECT) {
                    stop_candidates = 1;
                }
                last_detail = dr;
                break;
            }
            if (dstate == WF_NM_DEVICE_STATE_ACTIVATED) {
                const char *fallback_path = active_path;
                if (dact.active_path != NULL &&
                    strcmp(dact.active_path, "/") != 0) {
                    fallback_path = dact.active_path;
                }
                if (wf_target_active_now(bus, dev->path, fallback_path,
                                         target, target_len)) {
                    wf_device_active_free(&dact);
                    result = WF_JOIN_OK;
                    detail = 0;
                    goto cleanup;
                }
            }
            if (events.dev_failed) {
                wf_device_active_free(&dact);
                last_result = WF_JOIN_ERR_NOT_CONNECTED;
                last_detail = (int32_t)events.dev_failed_reason;
                break;
            }
            if (dstate == WF_NM_DEVICE_STATE_FAILED) {
                uint32_t fail_state = 0;
                uint32_t why = 0;
                (void)wf_get_device_state_reason(bus, dev->path, &fail_state, &why);
                (void)fail_state;
                wf_device_active_free(&dact);
                last_result = WF_JOIN_ERR_NOT_CONNECTED;
                last_detail = (int32_t)why;
                break;
            }
            uint32_t astate = 0;
            int ar = wf_get_uint32(bus, active_path, WF_NM_IFACE_ACTIVE, "State", &astate);
            if (ar < 0) {
                wf_device_active_free(&dact);
                last_result = wf_timeout_error(ar) ? WF_JOIN_ERR_ACCEPTED_NO_CONNECT
                                                   : WF_JOIN_ERR_NOT_CONNECTED;
                if (last_result == WF_JOIN_ERR_ACCEPTED_NO_CONNECT) {
                    stop_candidates = 1;
                }
                last_detail = ar;
                break;
            }
            if (astate == WF_NM_ACTIVE_STATE_DEACTIVATED) {
                wf_device_active_free(&dact);
                last_result = WF_JOIN_ERR_NOT_CONNECTED;
                last_detail = 4;
                break;
            }
            wf_device_active_free(&dact);
            if (wf_now_ms() >= deadline) {
                last_result = WF_JOIN_ERR_ACCEPTED_NO_CONNECT;
                last_detail = 0;
                stop_candidates = 1;
                break;
            }
            wf_sleep_ms(150u);
        }
        if (last_result == WF_JOIN_ERR_POWER_OFF ||
            last_result == WF_JOIN_ERR_NO_INTERFACE ||
            last_result == WF_JOIN_ERR_ACCEPTED_NO_CONNECT) {
            stop_candidates = 1;
        }
    }
    result = last_result;
    detail = last_detail;

cleanup:
    if (result != WF_JOIN_OK && activation_attempted && dev != NULL &&
        prev_conn_path != NULL && result != WF_JOIN_ERR_POWER_OFF &&
        result != WF_JOIN_ERR_NO_INTERFACE) {
        wf_rollback_previous(bus, dev->path, prev_conn_path,
                             baseline.active_path, baseline.conn_path,
                             attempt_actives, attempt_active_count,
                             attempt_conns, attempt_count, &events);
    }
    if (attempt_actives != NULL) {
        for (size_t i = 0; i < attempt_active_count; i++) {
            free(attempt_actives[i]);
        }
        free(attempt_actives);
    }
    free(attempt_conns);
    free(candidates);
    free(prev_conn_path);
    free(active_path);
    wf_device_active_free(&baseline);
    wf_bssid_list_free(&target_bssids);
    wf_saved_free(&saved);
    wf_devices_free(&devs);
    wf_bus_close(bus);
    wf_join_finish(job, result, detail);
}

static void *wf_join_thread(void *arg) {
    wf_join_worker((WFJoinJob *)arg);
    return NULL;
}

uint64_t wf_join_start(const uint8_t *ssid, uint64_t len) {
    if (ssid == NULL || len == 0 || len >= (uint64_t)WF_SSID_CAP) {
        return 0;
    }
    WFJoinJob *job = calloc(1, sizeof(WFJoinJob));
    if (job == NULL) {
        return 0;
    }
    job->ssid_len = (uint32_t)len;
    memcpy(job->ssid, ssid, (size_t)len);
    atomic_init(&job->state, WF_JOIN_PENDING);
    if (pthread_create(&job->thread, NULL, wf_join_thread, job) != 0) {
        free(job);
        return 0;
    }
    return (uint64_t)(uintptr_t)job;
}

int32_t wf_join_poll(uint64_t handle) {
    if (handle == 0) {
        return WF_JOIN_ERR_INVALID_HANDLE;
    }
    WFJoinJob *job = (WFJoinJob *)(uintptr_t)handle;
    return atomic_load_explicit(&job->state, memory_order_acquire);
}

int32_t wf_join_detail(uint64_t handle) {
    if (handle == 0) {
        return 0;
    }
    WFJoinJob *job = (WFJoinJob *)(uintptr_t)handle;
    return job->detail;
}

void wf_join_release(uint64_t handle) {
    if (handle == 0) {
        return;
    }
    WFJoinJob *job = (WFJoinJob *)(uintptr_t)handle;
    (void)pthread_join(job->thread, NULL);
    free(job);
}
