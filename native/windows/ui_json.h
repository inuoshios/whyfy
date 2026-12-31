/* Strict JSON decoding for the Whyfy popover UI model (native/whyfy.h). */
#ifndef WF_UI_JSON_H
#define WF_UI_JSON_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

typedef struct {
    char *data;
    size_t len;
} WfStr;

typedef struct {
    WfStr ssid;
    WfStr sub;
    WfStr badge;
    WfStr rssi;
    WfStr rssi_unit;
    int bars;
    int tone; /* 0 normal, 1 accent, 2 weak */
    bool current;
    bool best;
} WfRow;

typedef struct {
    int mode_live;
    WfStr menu_title;
    WfStr chip;
    int chip_tone; /* 0 accent, 1 warn, 2 muted */
    WfStr ssid;
    WfStr meta;
    WfStr rssi;
    WfStr rssi_unit;
    bool mood_weak;
    double *spark;
    size_t spark_count;
    bool auto_on;
    WfStr auto_caption;
    WfStr nearby_chip;
    WfRow *rows;
    size_t row_count;
    bool login_on;
    WfStr permission_title;
    WfStr permission_body;
    WfStr permission_button;
    WfStr notice;
} WfModel;

void wf_model_init(WfModel *m);
void wf_model_free(WfModel *m);

/* Parse one UiModel JSON object. Returns 1 on success (out populated; caller
 * must free it with wf_model_free) and 0 on invalid UTF-8/JSON or a non-object
 * root (out is left empty). `out` must be initialized with wf_model_init. */
int wf_model_parse(const uint8_t *json, uint64_t len, WfModel *out);

void wf_str_free(WfStr *s);
void wf_str_set(WfStr *s, const char *data, size_t len);

/* Strict RFC 3629 UTF-8 validation. */
int wf_utf8_valid(const uint8_t *s, size_t len);

/* Convert valid UTF-8 to a newly allocated NUL-terminated UTF-16 buffer.
 * Returns NULL on invalid UTF-8 or allocation failure. */
uint16_t *wf_utf8_to_utf16(const char *s, size_t len, size_t *out_units);

#endif
