/* Linux UI backend placeholder for the wf_* contract in native/whyfy.h.
 * There is no tray icon or popover yet; pump idles like an event loop with no
 * events so the shared app loop does not spin at full speed. */
#define _POSIX_C_SOURCE 200809L

#include "../whyfy.h"

#include <errno.h>
#include <time.h>

void wf_app_init(void) {}

void wf_ui_init(void) {}

void wf_ui_pump(double seconds) {
    if (!(seconds > 0.0)) {
        return;
    }
    if (seconds > 1.0e9) {
        seconds = 1.0e9;
    }
    long whole = (long)seconds;
    long nsec = (long)((seconds - (double)whole) * 1000000000.0);
    if (nsec < 0) {
        nsec = 0;
    }
    if (nsec >= 1000000000L) {
        whole += 1;
        nsec -= 1000000000L;
    }
    struct timespec req;
    req.tv_sec = (time_t)whole;
    req.tv_nsec = nsec;
    while (nanosleep(&req, &req) != 0 && errno == EINTR) {
    }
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
