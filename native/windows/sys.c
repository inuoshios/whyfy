/* Windows system backend placeholder for the wf_* contract in native/whyfy.h.
 * Result-returning calls report "not available"; log_append is a no-op. */
#include "../whyfy.h"

#include <stddef.h>

void wf_log_append(const uint8_t *path, uint64_t path_len,
                   const uint8_t *line, uint64_t line_len) {
    (void)path;
    (void)path_len;
    (void)line;
    (void)line_len;
}

int32_t wf_open_logs(const uint8_t *path, uint64_t len) {
    (void)path;
    (void)len;
    return -1;
}

int32_t wf_open_location_settings(void) {
    return -1;
}

int32_t wf_login_item_status(void) {
    return WF_LOGIN_UNAVAILABLE;
}

int32_t wf_login_item_set(int32_t on) {
    (void)on;
    return -1;
}

int32_t wf_single_instance(void) {
    return -1;
}

int32_t wf_process_id(void) {
    return -1;
}
