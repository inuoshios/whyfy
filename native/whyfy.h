/*
 * Whyfy native core contract.
 *
 * platform.blood declares the wf_* symbols below as an `extern service`; every
 * supported OS implements the same C ABI in its own native files. This header is
 * the single written contract for those implementations:
 *
 *   macOS:   native/whyfy.m (Wi-Fi, location, logs, login item, process) and
 *            native/whyfy_ui.m (menu bar item and popover)
 *   Linux:   native/linux/wifi.c, sys.c, ui.c
 *   Windows: native/windows/wifi.c, sys.c, ui.c
 *
 * ABI and data conventions
 * ------------------------
 * - All functions use the C calling convention. Strings are UTF-8 byte slices
 *   with an explicit byte length: they are NOT NUL-terminated and lengths are
 *   byte counts, not character counts. SSIDs are passed and returned as UTF-8;
 *   an implementation whose OS reports raw SSID bytes must convert to UTF-8.
 *   A network whose name is empty, cannot be represented as UTF-8, or is the
 *   literal string "<redacted>" is never returned as a real SSID.
 * - `[u8]` Blood arguments arrive as (pointer to bytes, uint64_t length).
 *   Output buffers arrive as (pointer, capacity) with capacity in bytes. The
 *   caller always passes non-NULL pointers and buffers of the capacities noted
 *   in platform.blood; implementations must never write past the capacity.
 * - `mut` scalar outputs arrive as non-NULL pointers. Implementations never
 *   zero caller byte buffers. The length/scalar outputs that are zeroed and
 *   when are documented per function: wf_wifi_current and wf_scan_at zero
 *   ssid_len, bssid_len, rssi, phy and security at entry (before any
 *   handle/error check); wf_preferred_at zeroes *out_len at entry and, for a
 *   valid index, sets it to the full name byte length even when the buffer is
 *   too small (returning -1 without copying); wf_wifi_iface has no length
 *   output and leaves the buffer untouched on failure.
 * - Success/failure codes use int32_t unless noted: 0 is success for
 *   operations whose return is a status code; functions that return counts
 *   or tri-state state return positive values for success (documented per
 *   function) and negative values for failure. 0 from a handle-returning
 *   function means no handle was created.
 * - RSSI values are dBm on the reporting interface's scale. 0 means "unknown /
 *   no reading" and is never treated as a strong signal. Live readings from
 *   wf_wifi_current and RSSI values from a scan can be on different scales;
 *   callers never compare them.
 * - Handles are opaque, non-zero uint64_t values returned by start and owned
 *   by the caller until release. Only handle 0 is checked as invalid;
 *   implementations do not validate other non-zero handles, so a non-zero
 *   handle must be exactly one returned by start and still alive. A handle is
 *   valid until release. Callers poll until a final (non-zero) result and
 *   only then read results (wf_scan_count, wf_scan_at, wf_join_detail) or
 *   release; they never call release while pending, never use a handle after
 *   release, and never release the same handle twice.
 * - All input buffers and strings are borrowed only for the duration of the
 *   call. An implementation that needs data later (for example wf_join_start's
 *   SSID or wf_ui_update's JSON) must copy it during the call.
 *
 * Threading and polling
 * ---------------------
 * The Blood runtime is single-threaded. Every wf_* function is called from the
 * one main thread that runs the application loop, except that the worker
 * started by wf_scan_start / wf_join_start runs on a background thread. The
 * main-thread rule is required by AppKit on macOS, and by GTK/Qt and Win32
 * message loops on Linux and Windows; implementations must not require Blood
 * to call UI functions from another thread.
 *
 * - wf_scan_start and wf_join_start must return promptly with a handle after
 *   copying their inputs and arranging the work asynchronously. They must not
 *   block the main loop. Workers must not call back into Blood, must not touch
 *   UI toolkit objects, and must communicate only through the job state read
 *   by the poll functions (release/acquire or equivalent synchronization).
 * - wf_scan_poll and wf_join_poll return 0 while the job is pending, 1 when
 *   finished successfully, and a negative error code on failure. The caller
 *   keeps pumping the UI and calling poll from the main thread until the
 *   result is non-zero, then either reads results or releases the handle.
 * - wf_ui_pump must be called on the main thread and services native UI
 *   events, timers, run-loop sources and callbacks (such as the location
 *   authorization callback) for at most `seconds`. It returns earlier after
 *   relevant input (mouse down/up, key down) so Blood can process clicks
 *   promptly. A UI backend must not block indefinitely in pump.
 * - Synchronous reads (wf_wifi_power, wf_wifi_iface, wf_wifi_current,
 *   wf_location_status, wf_login_item_status) must be cheap enough to call
 *   from the main loop. wf_preferred_refresh and wf_open_* may block briefly
 *   on an OS query or process launch, but must still return.
 * - wf_log_append is called from the main thread only. Logging failures must
 *   never crash or abort the app.
 *
 * Call order
 * ----------
 * The GUI loop starts with wf_app_init, checks wf_single_instance, creates
 * config/state directories, calls wf_ui_init, then wf_location_init and
 * wf_location_request, and enters the loop calling wf_ui_pump,
 * wf_ui_take_clicks, state reads/updates, and job polling. CLI modes are
 * separate processes: --scan calls only wf_process_id; --enable-login and
 * --disable-login call wf_login_item_set/wf_login_item_status; --status and
 * --help do not call native functions. Those selection functions must work
 * before wf_ui_init.
 */

#ifndef WHYFY_H
#define WHYFY_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WF_SSID_CAP 64u
#define WF_BSSID_CAP 32u
#define WF_NAME_CAP 64u
#define WF_IFACE_CAP 64u

/* wf_ui_take_clicks bitmask; keep in sync with platform.blood CLICK_*. */
#define WF_CLICK_AUTO (1u << 0)
#define WF_CLICK_SCAN (1u << 1)
#define WF_CLICK_RECONNECT (1u << 2)
#define WF_CLICK_LOGS (1u << 3)
#define WF_CLICK_LOCATION_SETTINGS (1u << 4)
#define WF_CLICK_QUIT (1u << 5)
#define WF_CLICK_LOGIN (1u << 6)

/*
 * Location authorization states.
 *
 * Values 0..4 are Apple's CLLocationManager.authorizationStatus numbering and
 * are what whyfy.platform.LOCATION_* and the shared app logic understand.
 * -1 means "status not known / not available yet".
 *
 * macOS returns the real CLLocationManager status and updates it
 * asynchronously from the main run loop (pumped by wf_ui_pump). Linux and
 * Windows have no CoreLocation prompt: if reading Wi-Fi names needs no OS
 * permission there, wf_location_init/request are no-ops and
 * wf_location_status should return WF_LOCATION_WHEN_IN_USE (4) so the app
 * proceeds; if an OS privacy gate exists, map its states to these values and
 * update the cached value from wf_ui_pump. Unimplemented stubs return
 * WF_LOCATION_UNKNOWN (-1), which keeps the app in its waiting/permission
 * state without claiming authorization.
 */
#define WF_LOCATION_NOT_DETERMINED 0
#define WF_LOCATION_RESTRICTED 1
#define WF_LOCATION_DENIED 2
#define WF_LOCATION_ALWAYS 3
#define WF_LOCATION_WHEN_IN_USE 4
#define WF_LOCATION_UNKNOWN (-1)

/*
 * Login-item status values.
 *
 * 0..3 are Apple's SMAppService.status numbering on macOS 13+.
 * WF_LOGIN_UNAVAILABLE (-1) is returned on older macOS and by any backend
 * that has no working start-at-login support yet. Linux/Windows backends that
 * implement autostart should return 0 when not registered, 1 when enabled,
 * and may return 3 when registration is unsupported on this install; value 2
 * is an approval-required state that only makes sense where the OS has an
 * explicit user approval step (macOS). wf_login_item_set returns 0 on success
 * and a non-zero error code on failure (macOS returns the NSError code, or -1
 * when unavailable); the app reports the non-zero code as a failure.
 */
#define WF_LOGIN_NOT_REGISTERED 0
#define WF_LOGIN_ENABLED 1
#define WF_LOGIN_REQUIRES_APPROVAL 2
#define WF_LOGIN_NOT_FOUND 3
#define WF_LOGIN_UNAVAILABLE (-1)

/*
 * Wi-Fi security codes.
 *
 * These follow CoreWLAN's CWSecurity raw numbering, which the shared
 * security_label() maps to display text:
 *   0 Open, 1 WEP, 2/3 WPA, 4/5 WPA2, 7/8 WPA Enterprise,
 *   9/10 WPA2 Enterprise, 11/13 WPA3, 12 WPA3 Enterprise, 14/15 OWE.
 * Negative values display as Unknown in whyfy.platform.security_label().
 * On macOS, wf_wifi_current casts CoreWLAN's raw CWSecurity value;
 * kCWSecurityUnknown (NSIntegerMax) truncates to -1 (WF_SECURITY_UNKNOWN).
 * wf_scan_at on macOS uses supportsSecurity checks and falls back to 0
 * (displayed as Open) when none of its known checks match. New Linux/Windows
 * backends should map their OS security flags to the canonical non-negative
 * values below (2, 4, 7, 9, 11, 12, 14; 0 only for genuinely open, 1 for WEP)
 * and return WF_SECURITY_UNKNOWN (-1) when the OS cannot tell, instead of
 * falling back to 0.
 */
#define WF_SECURITY_UNKNOWN (-1)
#define WF_SECURITY_OPEN 0
#define WF_SECURITY_WEP 1
#define WF_SECURITY_WPA 2
#define WF_SECURITY_WPA2 4
#define WF_SECURITY_WPA_ENTERPRISE 7
#define WF_SECURITY_WPA2_ENTERPRISE 9
#define WF_SECURITY_WPA3 11
#define WF_SECURITY_WPA3_ENTERPRISE 12
#define WF_SECURITY_OWE 14

/*
 * PHY mode codes. These follow the values mapped by whyfy.platform.phy_label;
 * 0 means unknown. Backends map their OS's radio protocol to these:
 * 1 = 802.11a, 2 = 802.11b, 3 = 802.11g, 4 = 802.11n, 5 = 802.11ac,
 * 6 = 802.11ax. Values outside 1..6 display as "unknown".
 */
#define WF_PHY_UNKNOWN 0
#define WF_PHY_11A 1
#define WF_PHY_11B 2
#define WF_PHY_11G 3
#define WF_PHY_11N 4
#define WF_PHY_11AC 5
#define WF_PHY_11AX 6

/* Scan job states returned by wf_scan_poll. */
#define WF_SCAN_PENDING 0
#define WF_SCAN_DONE 1
/* Common failure codes; other negative values are backend-specific failures. */
#define WF_SCAN_ERR_NO_INTERFACE (-1)
#define WF_SCAN_ERR_POWER_OFF (-2)
#define WF_SCAN_ERR_SCAN_FAILED (-3)
#define WF_SCAN_ERR_NO_MEMORY (-4)
#define WF_SCAN_ERR_INVALID_HANDLE (-100)

/*
 * Join job states returned by wf_join_poll. Only handle 0 is checked by
 * wf_join_poll (returning WF_JOIN_ERR_INVALID_HANDLE) and wf_join_release
 * treats handle 0 as a no-op; non-zero handles must be live handles from
 * wf_join_start. See wf_join_poll for the exact macOS result set and the
 * Linux/Windows backend meanings.
 */
#define WF_JOIN_PENDING 0
#define WF_JOIN_OK 1
#define WF_JOIN_ERR_NO_INTERFACE (-1)
#define WF_JOIN_ERR_POWER_OFF (-2)
#define WF_JOIN_ERR_NOT_IN_SCAN (-12)
#define WF_JOIN_ERR_ACCEPTED_NO_CONNECT (-14)
#define WF_JOIN_ERR_REJECTED (-23)
#define WF_JOIN_ERR_NOT_CONNECTED (-24)
#define WF_JOIN_ERR_INVALID_HANDLE (-100)

/* ------------------------------------------------------------------------- */
/* App and UI (all called on the main thread)                                 */
/* ------------------------------------------------------------------------- */

/*
 * Initialize the native application layer before any UI or Wi-Fi call.
 * macOS creates/shared NSApplication, sets accessory activation policy (no
 * Dock icon) and activates. Other platforms initialize their toolkit as
 * needed. Must tolerate being called once at startup; does not create the
 * menu bar item or window (wf_ui_init does that). No return value.
 */
void wf_app_init(void);

/*
 * Create the menu bar/status item and popover/window UI. Idempotent: calling
 * it more than once keeps the existing UI. Must be called after wf_app_init
 * on the main thread; CLI modes never call it.
 */
void wf_ui_init(void);

/*
 * Pump native UI events for at most `seconds` (a value <= 0 returns
 * immediately). Process all queued events, timers and callbacks, including
 * location authorization updates, then return. Return early after a mouse
 * down/up or key down event so the Blood loop can pick up clicks promptly. At
 * the deadline, drain any ready events before returning. Must not block past
 * the deadline. The placeholder UI stubs sleep for the requested duration
 * because they have no UI events to service.
 */
void wf_ui_pump(double seconds);

/*
 * Update the popover model from a UTF-8 JSON object in `json[0..len)`. The
 * bytes are borrowed only for the call. NULL or len == 0 is ignored; invalid
 * UTF-8/JSON or a non-object value is ignored. The object is the UiModel
 * defined in protocol.blood. Exact JSON field types:
 *   mode: string ("live" shows the live card; any other value shows the
 *         permission view),
 *   menu_title: string (status item title; empty means the fallback infinity
 *         glyph),
 *   chip: string, chip_tone: string ("warn", "muted", otherwise accent),
 *   ssid: string, meta: string,
 *   rssi: string (already formatted by Blood, e.g. "-46" / a minus sign and
 *         digits, or the em dash placeholder; never a JSON number),
 *   rssi_unit: string (normally "dBm", empty when no reading),
 *   mood: string ("weak" uses the warm accent, otherwise normal),
 *   spark: array of numbers (i64 values for the sparkline; a single point is
 *         repeated),
 *   auto_on: boolean, auto_caption: string, nearby_chip: string,
 *   rows: array of objects, each with:
 *     ssid: string, sub: string, badge: string,
 *     rssi: string (formatted like the model rssi, never a JSON number),
 *     rssi_unit: string, bars: integer 0..4,
 *     tone: string ("accent", "weak" or "normal"),
 *     current: boolean, best: boolean,
 *   login_on: boolean,
 *   permission_title: string, permission_body: string,
 *   permission_button: string, notice: string.
 * The native side only renders this model; it owns no switching policy. The
 * status item title updates even while the popover is closed. If the popover
 * is open, relayout and redraw immediately. Invalid bytes must not crash or
 * close the popover.
 */
void wf_ui_update(const uint8_t *json, uint64_t len);

/*
 * Return the accumulated click bitmask (WF_CLICK_*) and clear it. Returns 0
 * when no click is pending or the UI has not been initialized. Clicking a
 * control maps as: "auto" -> WF_CLICK_AUTO, "scan" -> WF_CLICK_SCAN,
 * "reconnect" -> WF_CLICK_RECONNECT, "logs" -> WF_CLICK_LOGS,
 * "location" -> WF_CLICK_LOCATION_SETTINGS, "quit" -> WF_CLICK_QUIT,
 * "login" -> WF_CLICK_LOGIN. Clicking outside the popover closes it.
 */
uint32_t wf_ui_take_clicks(void);

/*
 * Return 1 while the popover/window is visible, 0 when hidden or not
 * initialized. Used by the app to decide how much detail/refresh work to do.
 */
int32_t wf_ui_is_open(void);

/* ------------------------------------------------------------------------- */
/* Location permission                                                        */
/* ------------------------------------------------------------------------- */

/*
 * Initialize the location authorization source and cache the current status.
 * Idempotent. On macOS creates CLLocationManager and installs its delegate;
 * the status can change asynchronously from a prompt and is read by
 * wf_location_status after wf_ui_pump services callbacks. Other platforms
 * with no location gate make this a no-op (see WF_LOCATION_* above).
 */
void wf_location_init(void);

/*
 * Request location permission when the OS has a runtime prompt. No-op if
 * already decided or unsupported. On macOS calls
 * requestWhenInUseAuthorization on the initialized manager. Never blocks.
 */
void wf_location_request(void);

/*
 * Return the cached WF_LOCATION_* status. Returns WF_LOCATION_UNKNOWN (-1)
 * before wf_location_init has run and on platforms where the status is not
 * available yet. See the location constants for what Linux/Windows should
 * return once implemented.
 */
int32_t wf_location_status(void);

/* ------------------------------------------------------------------------- */
/* Wi-Fi state (synchronous main-thread reads)                                */
/* ------------------------------------------------------------------------- */

/*
 * Return 1 when Wi-Fi power is on, 0 when off, and -1 when there is no usable
 * interface or the platform cannot report power. Never turns power on or off.
 */
int32_t wf_wifi_power(void);

/*
 * Write the active Wi-Fi interface name as UTF-8 (no NUL) into `out`, which
 * has capacity `cap` bytes. Returns the number of bytes written (> 0), -1
 * when there is no interface/name is empty/unavailable, or -2 when the name
 * does not fit in `cap`. platform.blood supplies a 64-byte buffer
 * (WF_IFACE_CAP / WF_SSID_CAP). Implementations should not write partial data
 * on failure.
 */
int32_t wf_wifi_iface(uint8_t *out, uint64_t cap);

/*
 * Read the current connection. The length/scalar outputs (ssid_len,
 * bssid_len, rssi, phy, security) are zeroed first; the ssid/bssid buffers are
 * written only on success. Returns:
 *   1  connected; ssid/ssid_len set to the UTF-8 SSID (1..ssid_cap bytes),
 *      rssi set to the live dBm reading, and when with_details != 0, bssid/
 *      bssid_len set if available and fits, phy and security set to the
 *      current values. BSSID is UTF-8 text of colon-separated hex octets (or
 *      empty when unavailable); if it does not fit it is left empty.
 *   0  not connected, no usable/redacted SSID, or Wi-Fi is powered off.
 *  -1  no usable Wi-Fi interface (or platform unavailable).
 *  -2  SSID is longer than ssid_cap (or could not be encoded as UTF-8).
 * When with_details == 0, bssid/phy/security stay zero and only SSID/RSSI are
 * read; that is the cheap path used while the popover is closed. with_details
 * != 0 requests the extra fields. Never blocks on scanning.
 */
int32_t wf_wifi_current(uint8_t *ssid, uint64_t ssid_cap, uint64_t *ssid_len,
                        uint8_t *bssid, uint64_t bssid_cap, uint64_t *bssid_len,
                        int32_t *rssi, int32_t *phy, int32_t *security,
                        int32_t with_details);

/* ------------------------------------------------------------------------- */
/* Asynchronous Wi-Fi scan                                                    */
/* ------------------------------------------------------------------------- */

/*
 * Start an asynchronous scan and return its opaque handle, or 0 if a job
 * could not be created/started. Returns immediately; the worker must not block
 * the caller or call back into Blood. The scan must not include hidden
 * networks (macOS passes includeHidden:NO) and skips entries with empty,
 * redacted or non-UTF-8 SSIDs. Each stored record has SSID length strictly
 * less than WF_SSID_CAP (63 bytes max) and BSSID length less than
 * WF_BSSID_CAP (31 bytes max); BSSID is optional and may be empty.
 */
uint64_t wf_scan_start(void);

/*
 * Return the scan job state: WF_SCAN_PENDING (0) while running, WF_SCAN_DONE
 * (1) when records are ready, or a negative error code when the job failed
 * (WF_SCAN_ERR_* above; backend-specific negatives are allowed). Only handle
 * 0 is checked, returning WF_SCAN_ERR_INVALID_HANDLE (-100); any other value
 * must be a live handle returned by wf_scan_start. Safe to call from the main
 * thread while the worker runs (release/acquire synchronization).
 */
int32_t wf_scan_poll(uint64_t handle);

/*
 * Return the number of records when the scan has finished successfully, else
 * 0 (including handle 0). Only call after wf_scan_poll returned WF_SCAN_DONE
 * and before wf_scan_release. Record order is whatever the OS scan returned;
 * duplicate SSIDs/BSSIDs may be present.
 */
int32_t wf_scan_count(uint64_t handle);

/*
 * Copy record `idx` (0-based) from a finished job. ssid_len, bssid_len, rssi,
 * phy and security are zeroed first; the ssid/bssid buffers are written only
 * on success. Returns 0 on success, -1 when the handle is 0 or the job is not
 * done/has no such index, and -2 when the SSID does not fit in ssid_cap. On
 * success ssid_len is 1..ssid_cap; bssid_len is set when BSSID exists and
 * fits bssid_cap, otherwise 0 and the bssid buffer is left untouched; rssi,
 * phy and security are from the record. Only call after wf_scan_poll returned
 * WF_SCAN_DONE and before wf_scan_release.
 */
int32_t wf_scan_at(uint64_t handle, int32_t idx,
                   uint8_t *ssid, uint64_t ssid_cap, uint64_t *ssid_len,
                   uint8_t *bssid, uint64_t bssid_cap, uint64_t *bssid_len,
                   int32_t *rssi, int32_t *phy, int32_t *security);

/*
 * Release a scan job and all records owned by it. Only call after polling has
 * reached a final result (never while pending). Handle 0 is a safe no-op; the
 * handle is valid until this call and must not be used afterwards. Release
 * must be called exactly once for each non-zero started handle.
 */
void wf_scan_release(uint64_t handle);

/* ------------------------------------------------------------------------- */
/* Asynchronous join (saved networks)                                         */
/* ------------------------------------------------------------------------- */

/*
 * Start joining the saved network named by the bytes `ssid[0..len)`, and
 * return an opaque handle, or 0 when the pointer is NULL, len == 0,
 * len >= WF_SSID_CAP, or a job cannot be created. The call copies the bytes
 * and returns immediately. Only pointer/length are checked here: the bytes
 * are interpreted as UTF-8 by the worker, and invalid UTF-8 is accepted by
 * wf_join_start and later fails with poll result -1. Whyfy only joins networks
 * the OS already has saved credentials for; a backend must not invent
 * credentials or prompt for a password. Never turns Wi-Fi on or off. On macOS
 * the join tries the private CoreWiFi saved-profile path and falls back to
 * networksetup.
 */
uint64_t wf_join_start(const uint8_t *ssid, uint64_t len);

/*
 * Return the join job state: WF_JOIN_PENDING (0) while running,
 * WF_JOIN_OK (1) once connected, or a negative failure code. Safe to poll
 * from the main thread while the worker runs.
 *
 * macOS result set actually returned by wf_join_poll after a handle is
 * started (besides pending 0):
 *    1  connected
 *   -1  no usable interface, or the target SSID was empty / invalid UTF-8
 *   -2  Wi-Fi is powered off
 *  -12  wf_join_private's directed scan (scanForNetworksWithName) failed;
 *       wf_join_detail carries the NSError code or 0
 *  -14  CoreWiFi accepted the association but the interface did not connect
 *       within 10 seconds (wf_join_detail is 0)
 *  -23  the networksetup fallback failed to launch, exited non-zero, or
 *       printed a failure marker (wf_join_detail holds -10, -11 or -13)
 *  -24  the networksetup fallback ran but the interface did not connect
 *       within 10 seconds (wf_join_detail holds -10, -11 or -13)
 *  -100 wf_join_poll was called with handle 0 (not a job result)
 * -10 (CoreWiFi API unavailable), -11 (no matching saved PSK profile) and
 * -13 (airportd rejected the request) are never returned by wf_join_poll:
 * wf_join_worker retries those through networksetup and saves the private
 * code in wf_join_detail only if the fallback also fails.
 *
 * Linux and Windows backends must use these codes so the shared
 * join_error_label() in app.blood displays the matching message:
 *   -1  no usable Wi-Fi interface, or empty/invalid SSID
 *   -2  Wi-Fi is powered off
 *  -12  the target network is not present in the scan results
 *  -14  the join was accepted but the interface did not connect in time
 *  -23  the system rejected the join
 *  -24  the network did not connect / join failed
 *  -100 internal backend error (also returned by poll for handle 0)
 * Any other negative code is shown by the app as "unknown error"; avoid new
 * negative codes unless no listed code fits.
 */
int32_t wf_join_poll(uint64_t handle);

/*
 * Return the job's diagnostic detail code (0 when none). On macOS this is a
 * private-path failure code (-10, -11 or -13) or an NSError code from the
 * directed-scan failure; Linux/Windows backends may store a diagnostic code
 * here (0 when none). Only call after a final (non-zero) wf_join_poll result
 * and before wf_join_release; it must not be called while the job is pending.
 * Returns 0 for handle 0.
 */
int32_t wf_join_detail(uint64_t handle);

/*
 * Release a join job. Only call after polling has reached a final result
 * (never while the job is pending). Safe with handle 0; the caller must not
 * use the handle afterwards.
 */
void wf_join_release(uint64_t handle);

/* ------------------------------------------------------------------------- */
/* Saved (preferred) networks                                                 */
/* ------------------------------------------------------------------------- */

/*
 * Refresh and cache the OS's saved/preferred Wi-Fi network names
 * synchronously. On macOS this runs networksetup -listpreferredwirelessnetworks
 * (first line is a header and is skipped; names are trimmed, non-empty and
 * UTF-8). Returns the number of names on success (>= 0, including an empty
 * list), or a negative failure code (-2 helper unavailable/failed to launch,
 * -3 helper exited non-zero, -1 unavailable on other platforms). On failure
 * the cache is cleared and wf_preferred_count returns 0. Callers treat any
 * negative return as failure.
 */
int32_t wf_preferred_refresh(void);

/* Return the cached saved-network count, or 0 if never refreshed/failed. */
int32_t wf_preferred_count(void);

/*
 * Copy cached name `idx` as UTF-8 into `out` (capacity `cap`). Sets *out_len
 * to 0 first. Returns 0 on success (out_len is the name's byte length), -1
 * when idx is out of range/no cache or the name does not fit `cap` (on a
 * too-small buffer *out_len still receives the full byte length and nothing
 * is copied). Names longer than WF_NAME_CAP are skipped by the Blood wrapper.
 */
int32_t wf_preferred_at(int32_t idx, uint8_t *out, uint64_t cap, uint64_t *out_len);

/* ------------------------------------------------------------------------- */
/* Logs, settings, login item, process                                        */
/* ------------------------------------------------------------------------- */

/*
 * Append one log line to the UTF-8 file at `path[0..path_len)`. Writes
 * "YYYY-MM-DD HH:mm:ss <line>\n" with the local time, creating missing parent
 * directories and the file if needed. path/line are borrowed for the call. Errors
 * are swallowed: logging must never throw or crash the app. On macOS the
 * timestamp uses en_US_POSIX local time; implementations must preserve that
 * format. Threading: called from the main thread only (not synchronized for
 * concurrent writers).
 */
void wf_log_append(const uint8_t *path, uint64_t path_len,
                   const uint8_t *line, uint64_t line_len);

/*
 * Open the log file `path[0..len)` in the OS log/text viewer. On macOS, if the
 * file does not exist it attempts to create it, ignores the creation result,
 * then opens it with Console.app via NSWorkspace and falls back to default
 * file opening. Returns 0 when an open call succeeds and -1 for an empty path
 * or when opening fails (including when the file is still absent because
 * creation failed; creation failure is not reported separately). On
 * Linux/Windows implement with the native default viewer or return -1 when
 * unavailable; must not block the app loop for long.
 */
int32_t wf_open_logs(const uint8_t *path, uint64_t len);

/*
 * Open the OS location-privacy settings that govern Wi-Fi name access.
 * macOS opens x-apple.systempreferences:...Privacy_LocationServices. Returns
 * 0 on success, -1 on failure/unavailable. Backends whose OS has no such
 * settings should return -1 rather than opening an unrelated window.
 */
int32_t wf_open_location_settings(void);

/* See WF_LOGIN_* above: returns status 0..3, or WF_LOGIN_UNAVAILABLE (-1). */
int32_t wf_login_item_status(void);

/*
 * Register (on != 0) or unregister (on == 0) Whyfy as a start-at-login item.
 * Returns 0 on success; non-zero error code on failure (macOS NSError code,
 * or -1 when unavailable/unsupported). Must be usable from CLI mode before
 * wf_ui_init.
 */
int32_t wf_login_item_set(int32_t on);

/*
 * Single-instance guard for the GUI app. Returns 1 when this process is the
 * only Whyfy instance (or when no app identity is available on macOS),
 * 0 when another running instance owns the app identity, and a negative value
 * when the check is unavailable on this platform. Blood treats any non-zero
 * result as "continue", so a negative unavailable result lets the app run
 * while 0 makes it exit immediately. Must not require UI initialization.
 */
int32_t wf_single_instance(void);

/*
 * Return the current process id as int32_t (macOS/Linux getpid, Windows
 * GetCurrentProcessId), or -1 when unavailable. Used for CLI scan tokens and
 * diagnostics; must work before UI initialization.
 */
int32_t wf_process_id(void);

#ifdef __cplusplus
}
#endif

#endif /* WHYFY_H */
