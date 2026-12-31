/* Internal types shared by the Linux UI backend files. */
#ifndef WF_LINUX_UI_INTERNAL_H
#define WF_LINUX_UI_INTERNAL_H

#include <stdint.h>
#include <stddef.h>
#include <glib.h>
#include <cairo.h>
#include <pango/pango.h>

typedef struct WfUiRow {
    char *ssid;
    char *sub;
    char *badge;
    char *rssi;
    char *rssi_unit;
    char *tone;
    int bars;
    gboolean current;
    gboolean best;
} WfUiRow;

/* Untrusted JSON bounds: keeps a hostile update from allocating unbounded
 * text or growing the popover beyond the screen. */
#define WF_UI_MAX_JSON_BYTES 65536u
#define WF_UI_MAX_STRING_BYTES 1024u
#define WF_UI_MAX_ROWS 8u
#define WF_UI_MAX_SPARK 512u

typedef struct WfUiModel {
    char *mode;
    char *menu_title;
    char *chip;
    char *chip_tone;
    char *ssid;
    char *meta;
    char *rssi;
    char *rssi_unit;
    char *mood;
    gboolean auto_on;
    char *auto_caption;
    char *nearby_chip;
    GPtrArray *rows; /* WfUiRow* */
    gboolean login_on;
    char *permission_title;
    char *permission_body;
    char *permission_button;
    char *notice;
    GArray *spark; /* int64_t */
} WfUiModel;

enum {
    WF_CTRL_SCAN = 0,
    WF_CTRL_RECONNECT,
    WF_CTRL_AUTO,
    WF_CTRL_LOGIN,
    WF_CTRL_LOGS,
    WF_CTRL_QUIT,
    WF_CTRL_LOCATION,
    WF_CTRL_COUNT
};

typedef struct WfRect {
    double x;
    double y;
    double w;
    double h;
} WfRect;

typedef struct WfLayout {
    double width;
    double height;
    gboolean live;
    WfRect topline;
    WfRect hero;
    WfRect scan;
    WfRect reconnect;
    WfRect auto_card;
    WfRect section;
    WfRect list;
    WfRect perm_card;
    WfRect location;
    WfRect notice;
    WfRect footer;
    WfRect login;
    WfRect logs;
    WfRect quit;
} WfLayout;

typedef struct WfDrawState {
    int hover; /* WF_CTRL_* or -1 */
    int focus; /* WF_CTRL_* or -1 */
} WfDrawState;

/* ui_json.c */
void wf_model_init(WfUiModel *m);
void wf_model_clear(WfUiModel *m);
gboolean wf_model_parse(const uint8_t *json, size_t len, WfUiModel *out);

/* ui_draw.c */
void wf_draw_init(void);
void wf_layout_model(const WfUiModel *m, WfLayout *out);
void wf_draw_window(cairo_t *cr, const WfUiModel *m, const WfLayout *layout,
                    int dark, double margin, gboolean composited,
                    const WfDrawState *state);
double wf_measure_text(const char *text, double px, int weight, double kern,
                       gboolean number);
double wf_measure_paragraph(const char *text, double px, int weight, double width);
cairo_surface_t *wf_draw_status_icon(int pixel_size, gboolean dark);
gboolean wf_control_rect(const WfLayout *layout, int ctrl, WfRect *out);
const char *wf_control_key(int ctrl);

#endif
