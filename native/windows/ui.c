/* Windows UI backend placeholder for the wf_* contract in native/whyfy.h.
 * There is no tray icon or popover yet; pump idles like an event loop with no
 * events so the shared app loop does not spin at full speed. */
#include "../whyfy.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

void wf_app_init(void) {}

void wf_ui_init(void) {}

void wf_ui_pump(double seconds) {
    if (!(seconds > 0.0)) {
        return;
    }
    double ms = seconds * 1000.0;
    if (ms < 1.0) {
        ms = 1.0;
    }
    if (ms > 2147483647.0) {
        ms = 2147483647.0;
    }
    DWORD wait_ms = (DWORD)ms;
    Sleep(wait_ms);
}

void wf_ui_update(const uint8_t *json, uint64_t len) {
    (void)json;
    (void)len;
}

uint32_t wf_ui_take_clicks(void) {
    return 0u;
}

int32_t wf_ui_is_open(void) {
    return 0;
}
