/* Cairo/Pango rendering of the popover model.
 *
 * Geometry, colors, type sizes and states mirror native/whyfy_ui.m so the
 * Linux popover looks and behaves like the macOS one.
 */
#include "ui_internal.h"
#include "ui_test.h"

#include <math.h>
#include <pango/pangocairo.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define WF_WIDTH 356.0

typedef struct {
    double r, g, b, a;
} WfColor;

static char *g_font_family = NULL;
static PangoContext *g_measure_ctx = NULL;
static gboolean g_draw_initialized = FALSE;

static WfColor rgba(double r, double g, double b, double a) {
    WfColor c;
    c.r = r / 255.0;
    c.g = g / 255.0;
    c.b = b / 255.0;
    c.a = a;
    return c;
}

static WfColor with_alpha(WfColor c, double a) {
    c.a = a;
    return c;
}

static void set_source(cairo_t *cr, WfColor c) {
    cairo_set_source_rgba(cr, c.r, c.g, c.b, c.a);
}

/* MARK: - Theme (same palette as native/whyfy_ui.m) */

static WfColor ink(int d) { return d ? rgba(238, 247, 245, 1) : rgba(17, 34, 32, 1); }
static WfColor muted(int d) { return d ? rgba(151, 170, 166, 1) : rgba(100, 119, 115, 1); }
static WfColor faint(int d) { return d ? rgba(113, 132, 129, 1) : rgba(143, 160, 157, 1); }
static WfColor accent(int d) { return d ? rgba(100, 210, 192, 1) : rgba(31, 147, 132, 1); }
static WfColor accent_ink(int d) { return d ? rgba(8, 33, 30, 1) : rgba(255, 255, 255, 1); }
static WfColor accent_soft(int d) { return d ? rgba(100, 210, 192, 0.14) : rgba(31, 147, 132, 0.13); }
static WfColor warm(int d) { return d ? rgba(232, 166, 94, 1) : rgba(201, 123, 51, 1); }
static WfColor warm_soft(int d) { return d ? rgba(232, 166, 94, 0.14) : rgba(201, 123, 51, 0.14); }
static WfColor card(int d) { return d ? rgba(255, 255, 255, 0.065) : rgba(255, 255, 255, 0.52); }
static WfColor card_border(int d) { return d ? rgba(255, 255, 255, 0.11) : rgba(255, 255, 255, 0.84); }
static WfColor card_strong(int d) { return d ? rgba(255, 255, 255, 0.105) : rgba(255, 255, 255, 0.70); }
static WfColor glass_strong(int d) { return d ? rgba(36, 51, 53, 0.72) : rgba(255, 255, 255, 0.80); }
static WfColor hairline(int d) { return d ? rgba(255, 255, 255, 0.08) : rgba(18, 40, 38, 0.08); }
static WfColor orb_a(int d) { return d ? rgba(63, 137, 128, 1) : rgba(42, 87, 83, 1); }
static WfColor orb_b(int d) { return d ? rgba(23, 54, 51, 1) : rgba(16, 38, 35, 1); }
static WfColor orb_fg(int d) { (void)d; return rgba(244, 255, 252, 1); }
static WfColor dot_ring(int d) { return d ? rgba(24, 38, 40, 1) : rgba(243, 250, 248, 1); }
static WfColor track(int d) { return d ? rgba(127, 140, 137, 0.38) : rgba(127, 140, 137, 0.32); }
static WfColor panel_bg(int d) { return d ? rgba(23, 31, 32, 1) : rgba(234, 243, 242, 1); }

static WfColor spark_color(int d, const char *mood) {
    if (mood != NULL && strcmp(mood, "weak") == 0) {
        return d ? rgba(240, 171, 99, 1) : rgba(208, 132, 55, 1);
    }
    return accent(d);
}

/* MARK: - Fonts and text */

static void ensure_draw_init(void) {
    if (g_draw_initialized) {
        return;
    }
    g_draw_initialized = TRUE;
    static const char *candidates[] = {
        "Inter", "SF Pro Text", "Cantarell", "Noto Sans", "Ubuntu",
        "DejaVu Sans", "Liberation Sans", "sans-serif"
    };
    PangoFontMap *fm = pango_cairo_font_map_get_default();
    PangoContext *ctx = pango_font_map_create_context(fm);
    const char *chosen = NULL;
    if (ctx != NULL) {
        PangoFontFamily **families = NULL;
        int n = 0;
        pango_context_list_families(ctx, &families, &n);
        for (size_t c = 0; c < G_N_ELEMENTS(candidates) && chosen == NULL; c++) {
            for (int i = 0; i < n; i++) {
                const char *name = pango_font_family_get_name(families[i]);
                if (name != NULL && g_ascii_strcasecmp(name, candidates[c]) == 0) {
                    chosen = candidates[c];
                    break;
                }
            }
        }
        g_free(families);
    }
    g_font_family = g_strdup(chosen != NULL ? chosen : "sans-serif");
    if (ctx == NULL) {
        ctx = pango_font_map_create_context(fm);
    }
    g_measure_ctx = ctx;
}

void wf_draw_init(void) {
    ensure_draw_init();
}

static PangoFontDescription *make_font(double px, int weight) {
    ensure_draw_init();
    PangoFontDescription *fd = pango_font_description_new();
    pango_font_description_set_family(fd, g_font_family);
    pango_font_description_set_absolute_size(fd, px * PANGO_SCALE);
    pango_font_description_set_weight(fd, weight);
    return fd;
}

static void apply_text_attrs(PangoLayout *layout, double kern, gboolean number) {
    PangoAttrList *attrs = pango_attr_list_new();
    if (kern != 0.0) {
        PangoAttribute *a = pango_attr_letter_spacing_new((int)lround(kern * PANGO_SCALE));
        pango_attr_list_insert(attrs, a);
    }
    if (number) {
        PangoAttribute *a = pango_attr_font_features_new("tnum 1");
        pango_attr_list_insert(attrs, a);
    }
    pango_layout_set_attributes(layout, attrs);
    pango_attr_list_unref(attrs);
}

/*
 * Creates a layout for measurement or drawing. Caller frees layout and font.
 * width <= 0 means unconstrained. wrap chooses word wrapping instead of
 * single-line ellipsizing.
 */
static PangoLayout *make_layout(PangoContext *ctx, const char *text, double px,
                                int weight, double kern, gboolean number,
                                double width, PangoAlignment align, gboolean wrap,
                                gboolean ellipsize, PangoFontDescription **font_out) {
    PangoFontDescription *fd = make_font(px, weight);
    PangoLayout *layout = pango_layout_new(ctx);
    pango_layout_set_font_description(layout, fd);
    apply_text_attrs(layout, kern, number);
    pango_layout_set_text(layout, text != NULL ? text : "", -1);
    if (width > 0.0) {
        pango_layout_set_width(layout, (int)lround(width * PANGO_SCALE));
    }
    if (wrap) {
        pango_layout_set_wrap(layout, PANGO_WRAP_WORD_CHAR);
        pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_NONE);
        pango_layout_set_alignment(layout, align);
    } else {
        pango_layout_set_single_paragraph_mode(layout, TRUE);
        pango_layout_set_alignment(layout, align);
        if (ellipsize) {
            pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
        }
    }
    if (font_out != NULL) {
        *font_out = fd;
    } else {
        pango_font_description_free(fd);
    }
    return layout;
}

double wf_measure_text(const char *text, double px, int weight, double kern,
                       gboolean number) {
    ensure_draw_init();
    if (text == NULL || text[0] == '\0') {
        return 0.0;
    }
    PangoLayout *layout = make_layout(g_measure_ctx, text, px, weight, kern, number,
                                      0.0, PANGO_ALIGN_LEFT, FALSE, FALSE, NULL);
    PangoRectangle logical;
    pango_layout_get_extents(layout, NULL, &logical);
    double w = (double)logical.width / (double)PANGO_SCALE;
    g_object_unref(layout);
    return ceil(w - 1e-6);
}

double wf_measure_paragraph(const char *text, double px, int weight, double width) {
    ensure_draw_init();
    if (text == NULL || text[0] == '\0') {
        return 0.0;
    }
    PangoLayout *layout = make_layout(g_measure_ctx, text, px, weight, 0.0, FALSE,
                                      width, PANGO_ALIGN_CENTER, TRUE, FALSE, NULL);
    PangoRectangle logical;
    pango_layout_get_extents(layout, NULL, &logical);
    double h = (double)logical.height / (double)PANGO_SCALE;
    g_object_unref(layout);
    return ceil(h - 1e-6);
}

static void set_color(cairo_t *cr, WfColor c) {
    cairo_set_source_rgba(cr, c.r, c.g, c.b, c.a);
}

static void draw_text(cairo_t *cr, const char *text, double px, int weight,
                      WfColor color, double x, double y, double width,
                      PangoAlignment align, gboolean wrap, gboolean ellipsize,
                      double kern, gboolean number) {
    if (text == NULL || text[0] == '\0') {
        return;
    }
    PangoContext *ctx = pango_cairo_create_context(cr);
    PangoLayout *layout = make_layout(ctx, text, px, weight, kern, number,
                                      width, align, wrap, ellipsize, NULL);
    set_color(cr, color);
    cairo_move_to(cr, x, y);
    pango_cairo_show_layout(cr, layout);
    g_object_unref(layout);
    g_object_unref(ctx);
}

/* MARK: - Shape helpers */

static void rounded_rect_path(cairo_t *cr, double x, double y, double w,
                              double h, double r) {
    if (w <= 0.0 || h <= 0.0) {
        return;
    }
    double maxr = (w < h ? w : h) / 2.0;
    if (r > maxr) r = maxr;
    if (r < 0.0) r = 0.0;
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - r, y + r, r, -M_PI / 2.0, 0.0);
    cairo_arc(cr, x + w - r, y + h - r, r, 0.0, M_PI / 2.0);
    cairo_arc(cr, x + r, y + h - r, r, M_PI / 2.0, M_PI);
    cairo_arc(cr, x + r, y + r, r, M_PI, 3.0 * M_PI / 2.0);
    cairo_close_path(cr);
}

static void fill_rounded(cairo_t *cr, double x, double y, double w, double h,
                         double r, WfColor fill) {
    rounded_rect_path(cr, x, y, w, h, r);
    set_source(cr, fill);
    cairo_fill(cr);
}

static void stroke_rounded(cairo_t *cr, double x, double y, double w, double h,
                           double r, WfColor stroke, double width) {
    rounded_rect_path(cr, x, y, w, h, r);
    set_source(cr, stroke);
    cairo_set_line_width(cr, width);
    cairo_stroke(cr);
}

static void fill_stroke_rounded(cairo_t *cr, double x, double y, double w,
                                double h, double r, WfColor fill, WfColor stroke,
                                double width) {
    fill_rounded(cr, x, y, w, h, r, fill);
    stroke_rounded(cr, x, y, w, h, r, stroke, width);
}

static void fill_gradient_rounded(cairo_t *cr, double x, double y, double w,
                                  double h, double r, WfColor a, WfColor b,
                                  gboolean diagonal) {
    cairo_pattern_t *pat;
    if (diagonal) {
        pat = cairo_pattern_create_linear(x, y, x + w, y + h);
    } else {
        pat = cairo_pattern_create_linear(x, y, x, y + h);
    }
    cairo_pattern_add_color_stop_rgba(pat, 0.0, a.r, a.g, a.b, a.a);
    cairo_pattern_add_color_stop_rgba(pat, 1.0, b.r, b.g, b.b, b.a);
    rounded_rect_path(cr, x, y, w, h, r);
    cairo_set_source(cr, pat);
    cairo_fill(cr);
    cairo_pattern_destroy(pat);
}

static void fill_circle(cairo_t *cr, double cx, double cy, double r, WfColor c) {
    cairo_new_sub_path(cr);
    cairo_arc(cr, cx, cy, r, 0.0, 2.0 * M_PI);
    cairo_close_path(cr);
    set_source(cr, c);
    cairo_fill(cr);
}

static void fill_gradient_circle(cairo_t *cr, double cx, double cy, double r,
                                 WfColor a, WfColor b) {
    cairo_pattern_t *pat = cairo_pattern_create_linear(cx - r, cy - r, cx + r, cy + r);
    cairo_pattern_add_color_stop_rgba(pat, 0.0, a.r, a.g, a.b, a.a);
    cairo_pattern_add_color_stop_rgba(pat, 1.0, b.r, b.g, b.b, b.a);
    cairo_new_sub_path(cr);
    cairo_arc(cr, cx, cy, r, 0.0, 2.0 * M_PI);
    cairo_close_path(cr);
    cairo_set_source(cr, pat);
    cairo_fill(cr);
    cairo_pattern_destroy(pat);
}

/* MARK: - Vector icons (SF Symbols stand-ins) */

static void icon_stroke_begin(cairo_t *cr, WfColor c, double width) {
    set_source(cr, c);
    cairo_set_line_width(cr, width);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
}

static void draw_icon_infinity(cairo_t *cr, double cx, double cy, double w,
                               double h, WfColor color, double stroke) {
    double lx = w * 0.56;
    double ly = h * 0.44;
    cairo_new_path(cr);
    cairo_move_to(cr, cx, cy);
    cairo_curve_to(cr, cx - lx * 0.25, cy - ly, cx - lx, cy - ly * 0.85, cx - lx, cy);
    cairo_curve_to(cr, cx - lx, cy + ly * 0.85, cx - lx * 0.25, cy + ly, cx, cy);
    cairo_curve_to(cr, cx + lx * 0.25, cy - ly, cx + lx, cy - ly * 0.85, cx + lx, cy);
    cairo_curve_to(cr, cx + lx, cy + ly * 0.85, cx + lx * 0.25, cy + ly, cx, cy);
    icon_stroke_begin(cr, color, stroke);
    cairo_stroke(cr);
}

static void draw_icon_wifi(cairo_t *cr, double cx, double cy, double size, WfColor color) {
    double base = cy + size * 0.30;
    double lw = size * 0.105;
    fill_circle(cr, cx, base + size * 0.02, size * 0.075, color);
    icon_stroke_begin(cr, color, lw);
    static const double radii[] = { 0.26, 0.48, 0.70 };
    for (size_t i = 0; i < G_N_ELEMENTS(radii); i++) {
        double r = size * radii[i];
        cairo_new_path(cr);
        cairo_arc(cr, cx, base, r, M_PI + 0.72, 2.0 * M_PI - 0.72);
        cairo_stroke(cr);
    }
}

static void draw_icon_search(cairo_t *cr, double cx, double cy, double size, WfColor color) {
    double r = size * 0.28;
    double ox = cx - size * 0.07;
    double oy = cy - size * 0.07;
    icon_stroke_begin(cr, color, size * 0.135);
    cairo_new_path(cr);
    cairo_arc(cr, ox, oy, r, 0.0, 2.0 * M_PI);
    cairo_stroke(cr);
    cairo_new_path(cr);
    cairo_move_to(cr, ox + r * 0.70, oy + r * 0.70);
    cairo_line_to(cr, ox + size * 0.34, oy + size * 0.34);
    cairo_stroke(cr);
}

static void draw_icon_reconnect(cairo_t *cr, double cx, double cy, double size, WfColor color) {
    double r = size * 0.32;
    double lw = size * 0.125;
    icon_stroke_begin(cr, color, lw);
    /* Upper-right arc ending in an arrowhead. */
    cairo_new_path(cr);
    cairo_arc(cr, cx, cy, r, M_PI * 1.10, M_PI * 1.82);
    cairo_stroke(cr);
    /* Lower-left arc ending in an arrowhead. */
    cairo_new_path(cr);
    cairo_arc(cr, cx, cy, r, M_PI * 0.10, M_PI * 0.82);
    cairo_stroke(cr);

    /* Arrowheads: small filled triangles tangent to each arc end. */
    double ax1 = cx + r * cos(M_PI * 1.82);
    double ay1 = cy + r * sin(M_PI * 1.82);
    cairo_new_path(cr);
    cairo_move_to(cr, ax1 + size * 0.13, ay1 - size * 0.02);
    cairo_line_to(cr, ax1 - size * 0.03, ay1 - size * 0.13);
    cairo_line_to(cr, ax1 - size * 0.01, ay1 + size * 0.09);
    cairo_close_path(cr);
    set_source(cr, color);
    cairo_fill(cr);

    double ax2 = cx + r * cos(M_PI * 0.82);
    double ay2 = cy + r * sin(M_PI * 0.82);
    cairo_new_path(cr);
    cairo_move_to(cr, ax2 - size * 0.13, ay2 + size * 0.02);
    cairo_line_to(cr, ax2 + size * 0.03, ay2 + size * 0.13);
    cairo_line_to(cr, ax2 + size * 0.01, ay2 - size * 0.09);
    cairo_close_path(cr);
    set_source(cr, color);
    cairo_fill(cr);
}

static void draw_icon_location(cairo_t *cr, double cx, double cy, double size, WfColor color) {
    double h = size * 0.48;
    double w = size * 0.36;
    cairo_new_path(cr);
    cairo_move_to(cr, cx, cy - h);
    cairo_line_to(cr, cx + w, cy + h * 0.86);
    cairo_line_to(cr, cx, cy + h * 0.38);
    cairo_line_to(cr, cx - w, cy + h * 0.86);
    cairo_close_path(cr);
    set_source(cr, color);
    cairo_fill(cr);
}

static void draw_icon_arrow_right(cairo_t *cr, double cx, double cy, double size, WfColor color) {
    double lw = size * 0.14;
    icon_stroke_begin(cr, color, lw);
    cairo_new_path(cr);
    cairo_move_to(cr, cx - size * 0.34, cy);
    cairo_line_to(cr, cx + size * 0.28, cy);
    cairo_stroke(cr);
    cairo_new_path(cr);
    cairo_move_to(cr, cx + size * 0.06, cy - size * 0.24);
    cairo_line_to(cr, cx + size * 0.32, cy);
    cairo_line_to(cr, cx + size * 0.06, cy + size * 0.24);
    cairo_stroke(cr);
}

static void draw_icon_doc(cairo_t *cr, double cx, double cy, double size, WfColor color) {
    double lw = size * 0.11;
    double w = size * 0.66;
    double h = size * 0.82;
    double x = cx - w / 2.0;
    double y = cy - h / 2.0;
    double r = size * 0.12;
    icon_stroke_begin(cr, color, lw);
    rounded_rect_path(cr, x, y, w, h, r);
    cairo_stroke(cr);
    cairo_new_path(cr);
    cairo_move_to(cr, x + w * 0.22, y + h * 0.36);
    cairo_line_to(cr, x + w * 0.78, y + h * 0.36);
    cairo_move_to(cr, x + w * 0.22, y + h * 0.56);
    cairo_line_to(cr, x + w * 0.78, y + h * 0.56);
    cairo_move_to(cr, x + w * 0.22, y + h * 0.76);
    cairo_line_to(cr, x + w * 0.58, y + h * 0.76);
    cairo_stroke(cr);
}

static void draw_icon_power(cairo_t *cr, double cx, double cy, double size, WfColor color) {
    double lw = size * 0.125;
    double r = size * 0.33;
    icon_stroke_begin(cr, color, lw);
    cairo_new_path(cr);
    cairo_arc(cr, cx, cy + size * 0.05, r, -M_PI * 0.30, M_PI * 1.30);
    cairo_stroke(cr);
    cairo_new_path(cr);
    cairo_move_to(cr, cx, cy - size * 0.44);
    cairo_line_to(cr, cx, cy - size * 0.02);
    cairo_stroke(cr);
}

static void draw_knob(cairo_t *cr, double cx, double cy, double r) {
    /* Soft drop shadow. */
    for (int i = 2; i >= 1; i--) {
        fill_circle(cr, cx, cy + 1.0, r + i * 0.6, rgba(0, 0, 0, 0.07));
    }
    fill_circle(cr, cx, cy, r, rgba(255, 255, 255, 1));
}

/* MARK: - Layout */

static void rect_zero(WfRect *r) {
    r->x = r->y = r->w = r->h = 0.0;
}

void wf_layout_model(const WfUiModel *m, WfLayout *out) {
    ensure_draw_init();
    memset(out, 0, sizeof(*out));
    out->width = WF_WIDTH;
    out->live = m != NULL && strcmp(m->mode, "live") == 0;
    double y = 15.0;
    out->topline.x = 16.0;
    out->topline.y = y;
    out->topline.w = WF_WIDTH - 32.0;
    out->topline.h = 22.0;
    y += 22.0 + 11.0;

    if (out->live) {
        out->hero.x = 16.0;
        out->hero.y = y;
        out->hero.w = 324.0;
        out->hero.h = 73.0;
        y += 73.0 + 11.0;
        out->scan.x = 16.0;
        out->scan.y = y;
        out->scan.w = 157.0;
        out->scan.h = 60.0;
        out->reconnect.x = 16.0 + 167.0;
        out->reconnect.y = y;
        out->reconnect.w = 157.0;
        out->reconnect.h = 60.0;
        y += 60.0 + 10.0;
        out->auto_card.x = 16.0;
        out->auto_card.y = y;
        out->auto_card.w = 324.0;
        out->auto_card.h = 54.0;
        y += 54.0 + 12.0;
        out->section.x = 16.0;
        out->section.y = y;
        out->section.w = 324.0;
        out->section.h = 18.0;
        y += 18.0 + 6.0;
        guint count = m->rows != NULL ? m->rows->len : 0;
        double list_h = count > 0 ? (8.0 + (double)count * 42.0 + ((double)count - 1.0) * 2.0) : 56.0;
        out->list.x = 16.0;
        out->list.y = y;
        out->list.w = 324.0;
        out->list.h = list_h;
        y += list_h + 12.0;
    } else {
        const char *body = m != NULL ? m->permission_body : "";
        const char *button = m != NULL ? m->permission_button : "";
        double body_h = 18.0;
        double measured = wf_measure_paragraph(body, 11.5, PANGO_WEIGHT_MEDIUM, 268.0);
        if (measured > body_h) body_h = measured;
        double card_h = 18.0 + 52.0 + 5.0 + 12.0 + 2.0 + 21.0 + 3.0 + body_h +
                        (button != NULL && button[0] != '\0' ? 9.0 + 40.0 : 0.0) + 16.0;
        out->perm_card.x = 16.0;
        out->perm_card.y = y;
        out->perm_card.w = 324.0;
        out->perm_card.h = card_h;
        if (button != NULL && button[0] != '\0') {
            out->location.x = out->perm_card.x + 16.0;
            out->location.y = out->perm_card.y + card_h - 16.0 - 40.0;
            out->location.w = 292.0;
            out->location.h = 40.0;
        }
        y += card_h + 10.0;
        out->auto_card.x = 16.0;
        out->auto_card.y = y;
        out->auto_card.w = 324.0;
        out->auto_card.h = 54.0;
        y += 54.0 + 12.0;
    }

    const char *notice = m != NULL ? m->notice : "";
    if (notice != NULL && notice[0] != '\0') {
        out->notice.x = 16.0;
        out->notice.y = y;
        out->notice.w = 324.0;
        out->notice.h = 28.0;
        y += 28.0 + 10.0;
    }

    out->footer.x = 16.0;
    out->footer.y = y;
    out->footer.w = 324.0;
    out->footer.h = 34.0;
    double login_w = 79.0 + wf_measure_text("Start at login", 11.5, PANGO_WEIGHT_SEMIBOLD, 0.0, FALSE);
    out->login.x = 16.0;
    out->login.y = y;
    out->login.w = ceil(login_w);
    out->login.h = 34.0;
    double quit_w = wf_measure_text("Quit", 12.0, PANGO_WEIGHT_SEMIBOLD, 0.0, FALSE) + 28.0;
    out->quit.x = 340.0 - quit_w;
    out->quit.y = y;
    out->quit.w = quit_w;
    out->quit.h = 34.0;
    out->logs.x = 340.0 - quit_w - 6.0 - 34.0;
    out->logs.y = y;
    out->logs.w = 34.0;
    out->logs.h = 34.0;
    y += 34.0 + 14.0;
    out->height = y;
}

gboolean wf_control_rect(const WfLayout *layout, int ctrl, WfRect *out) {
    if (layout == NULL || out == NULL) {
        return FALSE;
    }
    WfRect r;
    rect_zero(&r);
    switch (ctrl) {
        case WF_CTRL_SCAN:
            if (!layout->live) return FALSE;
            r = layout->scan;
            break;
        case WF_CTRL_RECONNECT:
            if (!layout->live) return FALSE;
            r = layout->reconnect;
            break;
        case WF_CTRL_AUTO:
            if (!layout->live) return FALSE;
            r = layout->auto_card;
            break;
        case WF_CTRL_LOGIN:
            r = layout->login;
            break;
        case WF_CTRL_LOGS:
            r = layout->logs;
            break;
        case WF_CTRL_QUIT:
            r = layout->quit;
            break;
        case WF_CTRL_LOCATION:
            if (layout->live || layout->location.w <= 0.0) return FALSE;
            r = layout->location;
            break;
        default:
            return FALSE;
    }
    *out = r;
    return TRUE;
}

const char *wf_control_key(int ctrl) {
    switch (ctrl) {
        case WF_CTRL_SCAN: return "scan";
        case WF_CTRL_RECONNECT: return "reconnect";
        case WF_CTRL_AUTO: return "auto";
        case WF_CTRL_LOGIN: return "login";
        case WF_CTRL_LOGS: return "logs";
        case WF_CTRL_QUIT: return "quit";
        case WF_CTRL_LOCATION: return "location";
        default: return "";
    }
}

/* MARK: - Content drawing */

static void draw_bars(cairo_t *cr, double cx, double cy_bottom, int active,
                      int total, WfColor on, WfColor off) {
    static const double heights[4] = { 5.0, 8.0, 11.0, 14.0 };
    double bar_w = 2.5, gap = 2.0;
    if (total > 4) total = 4;
    if (total < 1) total = 1;
    if (active < 0) active = 0;
    if (active > total) active = total;
    double total_w = total * bar_w + (total - 1) * gap;
    double start_x = cx - total_w / 2.0;
    double base_y = cy_bottom;
    for (int i = 0; i < total; i++) {
        double h = heights[i];
        double r = start_x + i * (bar_w + gap);
        double y = base_y - h;
        rounded_rect_path(cr, r, y, bar_w, h, 1.25);
        set_source(cr, i < active ? on : off);
        cairo_fill(cr);
    }
}

static void draw_sparkline(cairo_t *cr, WfRect rect, const GArray *spark, WfColor color) {
    if (spark == NULL || spark->len == 0) {
        return;
    }
    guint count = spark->len;
    double min_v = 1e300, max_v = -1e300;
    for (guint i = 0; i < count; i++) {
        double v = (double)g_array_index(spark, int64_t, i);
        if (v < min_v) min_v = v;
        if (v > max_v) max_v = v;
    }
    if (count == 1) {
        /* Repeat the single point across the line, at the low end. */
        double y = rect.y + rect.h - 3.0;
        cairo_new_path(cr);
        cairo_move_to(cr, rect.x, y);
        cairo_line_to(cr, rect.x + rect.w, y);
        set_source(cr, color);
        cairo_set_line_width(cr, 1.8);
        cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
        cairo_stroke(cr);
        return;
    }
    if (max_v - min_v < 0.001) {
        max_v = min_v + 1.0;
    }
    cairo_new_path(cr);
    for (guint i = 0; i < count; i++) {
        double v = (double)g_array_index(spark, int64_t, i);
        double x = rect.x + rect.w * (double)i / (double)(count - 1);
        double norm = (v - min_v) / (max_v - min_v);
        double y = rect.y + rect.h - 3.0 - norm * (rect.h - 6.0);
        if (i == 0) {
            cairo_move_to(cr, x, y);
        } else {
            cairo_line_to(cr, x, y);
        }
    }
    cairo_pattern_t *pat = cairo_pattern_create_linear(0, rect.y, 0, rect.y + rect.h);
    cairo_pattern_add_color_stop_rgba(pat, 0.0, color.r, color.g, color.b, 0.16);
    cairo_pattern_add_color_stop_rgba(pat, 1.0, color.r, color.g, color.b, 0.02);
    cairo_line_to(cr, rect.x + rect.w, rect.y + rect.h);
    cairo_line_to(cr, rect.x, rect.y + rect.h);
    cairo_close_path(cr);
    cairo_set_source(cr, pat);
    cairo_fill(cr);
    cairo_pattern_destroy(pat);

    cairo_new_path(cr);
    for (guint i = 0; i < count; i++) {
        double v = (double)g_array_index(spark, int64_t, i);
        double x = rect.x + rect.w * (double)i / (double)(count - 1);
        double norm = (v - min_v) / (max_v - min_v);
        double y = rect.y + rect.h - 3.0 - norm * (rect.h - 6.0);
        if (i == 0) {
            cairo_move_to(cr, x, y);
        } else {
            cairo_line_to(cr, x, y);
        }
    }
    set_source(cr, color);
    cairo_set_line_width(cr, 1.8);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_stroke(cr);
}

static void draw_topline(cairo_t *cr, int dark, const WfUiModel *m, const WfLayout *l) {
    WfRect line = l->topline;
    double orb = 21.0;
    fill_gradient_circle(cr, line.x + orb / 2.0, line.y + orb / 2.0, orb / 2.0,
                         orb_a(dark), orb_b(dark));
    draw_icon_infinity(cr, line.x + orb / 2.0, line.y + orb / 2.0, 11.0, 11.0,
                       orb_fg(dark), 1.45);
    draw_text(cr, "Whyfy", 13.5, PANGO_WEIGHT_SEMIBOLD, ink(dark),
              line.x + orb + 7.0, line.y + 1.5, 140.0, PANGO_ALIGN_LEFT, FALSE,
              FALSE, -0.2, FALSE);

    const char *chip = m->chip;
    if (chip == NULL) chip = "";
    const char *tone = m->chip_tone;
    if (tone == NULL) tone = "";
    double tw = wf_measure_text(chip, 10.0, PANGO_WEIGHT_SEMIBOLD, 0.2, FALSE);
    double label_w = wf_measure_text("Whyfy", 13.5, PANGO_WEIGHT_SEMIBOLD, -0.2, FALSE);
    double max_cw = line.x + line.w - (line.x + orb + 7.0 + label_w + 8.0);
    if (max_cw < 36.0) max_cw = 36.0;
    double cw = 7.0 + 6.0 + 5.0 + tw + 9.0;
    if (cw > max_cw) cw = max_cw;
    double ch = 21.0;
    double cx = line.x + line.w - cw;
    double cy = line.y + 0.5;
    WfColor text_color, bg_color;
    if (strcmp(tone, "warn") == 0) {
        text_color = warm(dark);
        bg_color = warm_soft(dark);
    } else if (strcmp(tone, "muted") == 0) {
        text_color = muted(dark);
        bg_color = card(dark);
    } else {
        text_color = accent(dark);
        bg_color = accent_soft(dark);
    }
    fill_rounded(cr, cx, cy, cw, ch, ch / 2.0, bg_color);
    fill_circle(cr, cx + 7.0 + 3.0, cy + ch / 2.0, 3.0, text_color);
    draw_text(cr, chip, 10.0, PANGO_WEIGHT_SEMIBOLD, text_color,
              cx + 18.0, cy + 4.0, cw - 24.0, PANGO_ALIGN_LEFT, FALSE, TRUE,
              0.2, FALSE);
}

static void draw_tile(cairo_t *cr, WfRect tile, int ctrl, int dark, const WfDrawState *st,
                      gboolean alt, const char *title, const char *sub) {
    gboolean hover = st != NULL && st->hover == ctrl;
    WfColor fill;
    if (alt) {
        fill = hover ? card_strong(dark) : card(dark);
    } else {
        fill = hover ? (dark ? rgba(255, 255, 255, 0.11) : rgba(255, 255, 255, 0.92))
                     : glass_strong(dark);
    }
    fill_stroke_rounded(cr, tile.x, tile.y, tile.w, tile.h, 26.0, fill, card_border(dark), 1.0);
    double ox = tile.x + 8.0;
    double oy = tile.y + 11.0;
    double os = 38.0;
    double ocx = ox + os / 2.0;
    double ocy = oy + os / 2.0;
    if (alt) {
        fill_stroke_rounded(cr, ox, oy, os, os, 19.0, card_strong(dark), card_border(dark), 1.0);
        draw_icon_reconnect(cr, ocx, ocy, 18.0, accent(dark));
    } else {
        fill_gradient_circle(cr, ocx, ocy, 19.0, orb_a(dark), orb_b(dark));
        draw_icon_search(cr, ocx, ocy, 18.5, orb_fg(dark));
    }
    double tx = tile.x + 8.0 + 38.0 + 9.0;
    double tw = tile.x + tile.w - 10.0 - tx;
    draw_text(cr, title, 13.0, PANGO_WEIGHT_SEMIBOLD, ink(dark), tx, tile.y + 14.0,
              tw, PANGO_ALIGN_LEFT, FALSE, FALSE, -0.15, FALSE);
    draw_text(cr, sub, 10.5, PANGO_WEIGHT_MEDIUM, muted(dark), tx, tile.y + 31.0,
              tw, PANGO_ALIGN_LEFT, FALSE, TRUE, 0.0, FALSE);
}

static void draw_auto_card(cairo_t *cr, WfRect c, int ctrl, int dark,
                           const WfUiModel *m, const WfDrawState *st, gboolean is_muted) {
    gboolean on = is_muted ? FALSE : m->auto_on;
    gboolean hover = !is_muted && st != NULL && st->hover == ctrl;
    fill_stroke_rounded(cr, c.x, c.y, c.w, c.h, 22.0, hover ? card_strong(dark) : card(dark),
                        card_border(dark), 1.0);
    double ox = c.x + 9.0, oy = c.y + 9.0, os = 36.0;
    double ocx = ox + os / 2.0, ocy = oy + os / 2.0;
    if (on) {
        fill_rounded(cr, ox, oy, os, os, 18.0, accent_soft(dark));
    } else {
        fill_stroke_rounded(cr, ox, oy, os, os, 18.0, card(dark), card_border(dark), 1.0);
    }
    draw_icon_infinity(cr, ocx, ocy, 19.0, 19.0, on ? accent(dark) : muted(dark), 1.95);
    double tx = c.x + 9.0 + 36.0 + 10.0;
    double tw = (c.x + c.w - 11.0 - 42.0 - 10.0) - tx;
    draw_text(cr, "Auto switch", 13.0, PANGO_WEIGHT_SEMIBOLD, ink(dark), tx, c.y + 9.0,
              tw, PANGO_ALIGN_LEFT, FALSE, FALSE, -0.15, FALSE);
    const char *caption = is_muted ? "Paused until Location access is allowed" : m->auto_caption;
    if (caption == NULL) caption = "";
    draw_text(cr, caption, 10.5, PANGO_WEIGHT_MEDIUM, muted(dark), tx, c.y + 26.0,
              tw, PANGO_ALIGN_LEFT, FALSE, TRUE, 0.0, FALSE);

    WfRect track_rect;
    track_rect.x = c.x + c.w - 11.0 - 42.0;
    track_rect.y = c.y + 14.0;
    track_rect.w = 42.0;
    track_rect.h = 26.0;
    fill_rounded(cr, track_rect.x, track_rect.y, track_rect.w, track_rect.h, 13.0,
                 on ? accent(dark) : track(dark));
    double knob_x = track_rect.x + (on ? 18.0 : 2.0) + 11.0;
    double knob_y = track_rect.y + 2.0 + 11.0;
    draw_knob(cr, knob_x, knob_y, 11.0);
}

static void draw_net_list(cairo_t *cr, int dark, const WfUiModel *m, const WfLayout *l) {
    WfRect list = l->list;
    fill_stroke_rounded(cr, list.x, list.y, list.w, list.h, 22.0, card(dark),
                        card_border(dark), 1.0);
    if (m->rows == NULL || m->rows->len == 0) {
        draw_text(cr, "No saved networks nearby", 11.5, PANGO_WEIGHT_MEDIUM, muted(dark),
                  list.x + 12.0, list.y + 20.0, list.w - 24.0, PANGO_ALIGN_CENTER,
                  FALSE, TRUE, 0.0, FALSE);
        return;
    }
    for (guint i = 0; i < m->rows->len; i++) {
        WfUiRow *row = g_ptr_array_index(m->rows, i);
        WfRect r;
        r.x = list.x + 4.0;
        r.y = list.y + 4.0 + (double)i * 44.0;
        r.w = list.w - 8.0;
        r.h = 42.0;
        if (i > 0) {
            set_source(cr, hairline(dark));
            cairo_set_line_width(cr, 1.0);
            cairo_new_path(cr);
            cairo_move_to(cr, list.x + 44.0, r.y - 1.5);
            cairo_line_to(cr, list.x + list.w - 10.0, r.y - 1.5);
            cairo_stroke(cr);
        }
        if (row->best) {
            fill_rounded(cr, r.x, r.y, r.w, r.h, 18.0, accent_soft(dark));
        } else if (row->current) {
            fill_rounded(cr, r.x, r.y, r.w, r.h, 18.0, card_strong(dark));
        }
        double omx = r.x + 6.0 + 15.0;
        double omy = r.y + 6.0 + 15.0;
        WfColor bar_on, bar_off;
        if (strcmp(row->tone, "accent") == 0) {
            fill_gradient_circle(cr, omx, omy, 15.0, orb_a(dark), orb_b(dark));
            bar_on = orb_fg(dark);
            bar_off = with_alpha(orb_fg(dark), 0.22);
        } else {
            fill_stroke_rounded(cr, r.x + 6.0, r.y + 6.0, 30.0, 30.0, 15.0,
                                card_strong(dark), card_border(dark), 1.0);
            bar_on = strcmp(row->tone, "weak") == 0 ? warm(dark) : muted(dark);
            bar_off = with_alpha(bar_on, 0.22);
        }
        draw_bars(cr, omx, r.y + 6.0 + 30.0 - 8.0, row->bars, 4, bar_on, bar_off);

        double main_x = r.x + 46.0;
        const char *rssi = row->rssi != NULL ? row->rssi : "";
        const char *unit = row->rssi_unit != NULL ? row->rssi_unit : "";
        double rw = wf_measure_text(rssi, 12.0, PANGO_WEIGHT_SEMIBOLD, -0.1, TRUE);
        double uw = unit[0] != '\0' ? wf_measure_text(unit, 9.5, PANGO_WEIGHT_SEMIBOLD, 0.0, FALSE) : 0.0;
        double rssi_w = rw + (unit[0] != '\0' ? 2.0 + uw : 0.0);
        double rx = r.x + r.w - 8.0 - rssi_w;
        draw_text(cr, rssi, 12.0, PANGO_WEIGHT_SEMIBOLD, ink(dark), rx, r.y + 13.0,
                  rw + 1.0, PANGO_ALIGN_LEFT, FALSE, FALSE, -0.1, TRUE);
        if (unit[0] != '\0') {
            draw_text(cr, unit, 9.5, PANGO_WEIGHT_SEMIBOLD, faint(dark), rx + rw + 2.0,
                      r.y + 16.0, uw + 1.0, PANGO_ALIGN_LEFT, FALSE, FALSE, 0.0, FALSE);
        }
        double main_w = rx - 6.0 - main_x;
        const char *name = row->ssid != NULL ? row->ssid : "";
        const char *badge = row->badge != NULL ? row->badge : "";
        char *badge_upper = g_utf8_strup(badge, -1);
        double badge_w = badge_upper[0] != '\0'
                             ? wf_measure_text(badge_upper, 8.5, PANGO_WEIGHT_BOLD, 0.55, FALSE) + 12.0
                             : 0.0;
        double name_max = main_w - (badge_w > 0.0 ? badge_w + 6.0 : 0.0);
        if (name_max < 1.0) name_max = 1.0;
        double actual_name_w = wf_measure_text(name, 12.5, PANGO_WEIGHT_SEMIBOLD, -0.1, FALSE);
        if (actual_name_w > name_max) actual_name_w = name_max;
        draw_text(cr, name, 12.5, PANGO_WEIGHT_SEMIBOLD, ink(dark), main_x, r.y + 6.0,
                  name_max, PANGO_ALIGN_LEFT, FALSE, TRUE, -0.1, FALSE);
        if (badge_w > 0.0) {
            WfRect br;
            br.x = main_x + actual_name_w + 6.0;
            br.y = r.y + 7.0;
            br.w = badge_w;
            br.h = 13.0;
            if (strcmp(badge, "Best") == 0) {
                fill_rounded(cr, br.x, br.y, br.w, br.h, 6.5, accent(dark));
                draw_text(cr, badge_upper, 8.5, PANGO_WEIGHT_BOLD, accent_ink(dark),
                          br.x + 6.0, br.y + 2.0, br.w - 12.0, PANGO_ALIGN_CENTER,
                          FALSE, FALSE, 0.55, FALSE);
            } else {
                fill_stroke_rounded(cr, br.x, br.y, br.w, br.h, 6.5, card_strong(dark),
                                    hairline(dark), 1.0);
                draw_text(cr, badge_upper, 8.5, PANGO_WEIGHT_BOLD, muted(dark),
                          br.x + 6.0, br.y + 2.0, br.w - 12.0, PANGO_ALIGN_CENTER,
                          FALSE, FALSE, 0.55, FALSE);
            }
        }
        g_free(badge_upper);
        draw_text(cr, row->sub != NULL ? row->sub : "", 10.5, PANGO_WEIGHT_MEDIUM,
                  muted(dark), main_x, r.y + 24.0, main_w, PANGO_ALIGN_LEFT, FALSE,
                  TRUE, 0.0, FALSE);
    }
}

static void draw_live(cairo_t *cr, int dark, const WfUiModel *m, const WfLayout *l,
                      const WfDrawState *st) {
    WfColor spark = spark_color(dark, m->mood);
    WfRect hero = l->hero;
    WfColor hero_top = dark ? rgba(255, 255, 255, 0.105) : rgba(255, 255, 255, 0.74);
    WfColor hero_bot = dark ? rgba(255, 255, 255, 0.035) : rgba(255, 255, 255, 0.36);
    fill_gradient_rounded(cr, hero.x, hero.y, hero.w, hero.h, 24.0, hero_top, hero_bot, FALSE);
    stroke_rounded(cr, hero.x, hero.y, hero.w, hero.h, 24.0, card_border(dark), 1.0);

    double orb_x = hero.x + 12.0;
    double orb_y = hero.y + 12.5;
    double orb_s = 48.0;
    fill_gradient_circle(cr, orb_x + orb_s / 2.0, orb_y + orb_s / 2.0, orb_s / 2.0,
                         orb_a(dark), orb_b(dark));
    draw_icon_wifi(cr, orb_x + orb_s / 2.0, orb_y + orb_s / 2.0, 25.0, orb_fg(dark));
    double dot_x = orb_x + orb_s - 12.5;
    double dot_y = orb_y + orb_s - 13.5;
    fill_circle(cr, dot_x + 6.5, dot_y + 6.5, 6.5, dot_ring(dark));
    fill_circle(cr, dot_x + 6.5, dot_y + 6.5, 4.0, spark);

    double main_x = hero.x + 71.0;
    double right_w = 84.0;
    double main_w = hero.x + hero.w - 13.0 - right_w - 8.0 - main_x;
    draw_text(cr, "CURRENT NETWORK", 9.5, PANGO_WEIGHT_BOLD, faint(dark),
              main_x, hero.y + 11.5, main_w, PANGO_ALIGN_LEFT, FALSE, FALSE, 1.2, FALSE);
    draw_text(cr, m->ssid != NULL ? m->ssid : "", 17.0, PANGO_WEIGHT_SEMIBOLD, ink(dark),
              main_x, hero.y + 23.0, main_w, PANGO_ALIGN_LEFT, FALSE, TRUE, -0.3, FALSE);
    draw_text(cr, m->meta != NULL ? m->meta : "", 11.0, PANGO_WEIGHT_MEDIUM, muted(dark),
              main_x, hero.y + 46.0, main_w, PANGO_ALIGN_LEFT, FALSE, TRUE, 0.0, FALSE);

    const char *rssi = m->rssi != NULL ? m->rssi : "";
    const char *unit = m->rssi_unit != NULL ? m->rssi_unit : "";
    double rw = wf_measure_text(rssi, 27.0, PANGO_WEIGHT_SEMIBOLD, -0.8, TRUE);
    double uw = unit[0] != '\0' ? wf_measure_text(unit, 10.0, PANGO_WEIGHT_SEMIBOLD, 0.0, FALSE) : 0.0;
    double gap = unit[0] != '\0' ? 3.0 : 0.0;
    double total_w = rw + gap + uw;
    double right_edge = hero.x + hero.w - 13.0;
    draw_text(cr, rssi, 27.0, PANGO_WEIGHT_SEMIBOLD, ink(dark), right_edge - total_w,
              hero.y + 9.0, rw + 2.0, PANGO_ALIGN_LEFT, FALSE, FALSE, -0.8, TRUE);
    if (unit[0] != '\0') {
        draw_text(cr, unit, 10.0, PANGO_WEIGHT_SEMIBOLD, muted(dark), right_edge - uw,
                  hero.y + 22.0, uw + 1.0, PANGO_ALIGN_LEFT, FALSE, FALSE, 0.0, FALSE);
    }
    WfRect spark_rect;
    spark_rect.x = right_edge - 84.0;
    spark_rect.y = hero.y + 43.0;
    spark_rect.w = 84.0;
    spark_rect.h = 22.0;
    draw_sparkline(cr, spark_rect, m->spark, spark);

    draw_tile(cr, l->scan, WF_CTRL_SCAN, dark, st, FALSE, "Scan now", "Refresh nearby");
    draw_tile(cr, l->reconnect, WF_CTRL_RECONNECT, dark, st, TRUE, "Reconnect", "Join strongest");
    draw_auto_card(cr, l->auto_card, WF_CTRL_AUTO, dark, m, st, FALSE);

    WfRect section = l->section;
    draw_text(cr, "SAVED NEARBY", 9.5, PANGO_WEIGHT_BOLD, faint(dark),
              section.x + 4.0, section.y + 2.5, 140.0, PANGO_ALIGN_LEFT, FALSE, FALSE,
              1.2, FALSE);
    const char *chip = m->nearby_chip != NULL ? m->nearby_chip : "";
    if (chip[0] != '\0') {
        double text_w = wf_measure_text(chip, 10.0, PANGO_WEIGHT_SEMIBOLD, 0.0, FALSE);
        /* 16px pill padding plus 2px so Pango's ellipsizer does not cut text
         * that fits (macOS measures with ceil too). */
        double cw = text_w + 18.0;
        if (cw > 190.0) cw = 190.0;
        WfRect chip_rect;
        chip_rect.x = section.x + section.w - cw;
        chip_rect.y = section.y;
        chip_rect.w = cw;
        chip_rect.h = 18.0;
        fill_stroke_rounded(cr, chip_rect.x, chip_rect.y, chip_rect.w, chip_rect.h,
                            9.0, card(dark), card_border(dark), 1.0);
        draw_text(cr, chip, 10.0, PANGO_WEIGHT_SEMIBOLD, muted(dark),
                  chip_rect.x + 8.0, chip_rect.y + 2.5, cw - 16.0, PANGO_ALIGN_CENTER,
                  FALSE, TRUE, 0.0, FALSE);
    }
    draw_net_list(cr, dark, m, l);
}

static void draw_permission(cairo_t *cr, int dark, const WfUiModel *m, const WfLayout *l,
                            const WfDrawState *st) {
    WfRect card_rect = l->perm_card;
    fill_stroke_rounded(cr, card_rect.x, card_rect.y, card_rect.w, card_rect.h, 24.0,
                        card(dark), card_border(dark), 1.0);
    double cx = card_rect.x + card_rect.w / 2.0;
    double orb_s = 52.0;
    double orb_y = card_rect.y + 18.0;
    fill_gradient_circle(cr, cx, orb_y + orb_s / 2.0, orb_s / 2.0,
                         rgba(109, 87, 64, 1), rgba(43, 34, 24, 1));
    draw_icon_location(cr, cx, orb_y + orb_s / 2.0, 23.0, rgba(255, 230, 196, 1));
    double y = orb_y + orb_s + 5.0;
    draw_text(cr, "PERMISSION NEEDED", 9.5, PANGO_WEIGHT_BOLD, warm(dark),
              card_rect.x + 16.0, y, 292.0, PANGO_ALIGN_CENTER, FALSE, FALSE, 1.2, FALSE);
    y += 12.0 + 2.0;
    draw_text(cr, m->permission_title != NULL ? m->permission_title : "",
              16.0, PANGO_WEIGHT_SEMIBOLD, ink(dark), card_rect.x + 16.0, y, 292.0,
              PANGO_ALIGN_CENTER, FALSE, TRUE, -0.25, FALSE);
    y += 21.0 + 3.0;
    const char *body = m->permission_body != NULL ? m->permission_body : "";
    double body_h = wf_measure_paragraph(body, 11.5, PANGO_WEIGHT_MEDIUM, 268.0);
    if (body_h < 18.0) body_h = 18.0;
    draw_text(cr, body, 11.5, PANGO_WEIGHT_MEDIUM, muted(dark), cx - 134.0, y, 268.0,
              PANGO_ALIGN_CENTER, TRUE, FALSE, 0.0, FALSE);
    y += body_h + 9.0;
    const char *button = m->permission_button != NULL ? m->permission_button : "";
    if (button[0] != '\0') {
        WfRect br = l->location;
        gboolean hover = st != NULL && st->hover == WF_CTRL_LOCATION;
        WfColor ga = hover ? rgba(56, 115, 107, 1) : orb_a(dark);
        WfColor gb = hover ? rgba(22, 52, 48, 1) : orb_b(dark);
        fill_gradient_rounded(cr, br.x, br.y, br.w, br.h, 20.0, ga, gb, TRUE);
        double tw = wf_measure_text(button, 12.5, PANGO_WEIGHT_SEMIBOLD, -0.1, FALSE);
        double total_w = tw + 6.0 + 12.0;
        double sx = br.x + br.w / 2.0 - total_w / 2.0;
        draw_text(cr, button, 12.5, PANGO_WEIGHT_SEMIBOLD, orb_fg(dark), sx,
                  br.y + br.h / 2.0 - 8.0, tw + 1.0, PANGO_ALIGN_LEFT, FALSE, FALSE,
                  -0.1, FALSE);
        draw_icon_arrow_right(cr, sx + tw + 6.0 + 6.0, br.y + br.h / 2.0, 12.0, orb_fg(dark));
    }
    draw_auto_card(cr, l->auto_card, WF_CTRL_AUTO, dark, m, NULL, TRUE);
}

static void draw_notice(cairo_t *cr, int dark, const WfUiModel *m, const WfLayout *l) {
    const char *notice = m->notice != NULL ? m->notice : "";
    if (notice[0] == '\0' || l->notice.w <= 0.0) {
        return;
    }
    WfRect r = l->notice;
    WfColor bg = dark ? rgba(240, 250, 248, 0.94) : rgba(17, 34, 32, 0.88);
    WfColor fg = dark ? rgba(13, 28, 26, 1) : rgba(244, 255, 252, 1);
    fill_rounded(cr, r.x, r.y, r.w, r.h, 14.0, bg);
    draw_text(cr, notice, 11.0, PANGO_WEIGHT_SEMIBOLD, fg, r.x + 13.0, r.y + 7.0,
              r.w - 26.0, PANGO_ALIGN_CENTER, FALSE, TRUE, 0.0, FALSE);
}

static void draw_footer(cairo_t *cr, int dark, const WfUiModel *m, const WfLayout *l,
                        const WfDrawState *st) {
    gboolean login_on = m->login_on;
    WfRect login = l->login;
    gboolean login_hover = st != NULL && st->hover == WF_CTRL_LOGIN;
    fill_stroke_rounded(cr, login.x, login.y, login.w, login.h, login.h / 2.0,
                        login_hover ? card_strong(dark) : card(dark), card_border(dark), 1.0);
    WfRect orb;
    orb.x = login.x + 4.0;
    orb.y = login.y + 4.0;
    orb.w = 26.0;
    orb.h = 26.0;
    fill_stroke_rounded(cr, orb.x, orb.y, orb.w, orb.h, 13.0, card_strong(dark),
                        card_border(dark), 1.0);
    draw_icon_power(cr, orb.x + 13.0, orb.y + 13.0, 13.0, accent(dark));
    draw_text(cr, "Start at login", 11.5, PANGO_WEIGHT_SEMIBOLD, ink(dark),
              login.x + 37.0, login.y + 10.0,
              login.w - 37.0 - 7.0 - 28.0 - 5.0, PANGO_ALIGN_LEFT, FALSE, FALSE,
              -0.1, FALSE);
    WfRect mini;
    mini.x = login.x + login.w - 7.0 - 28.0;
    mini.y = login.y + (login.h - 17.0) / 2.0;
    mini.w = 28.0;
    mini.h = 17.0;
    fill_rounded(cr, mini.x, mini.y, mini.w, mini.h, 8.5,
                 login_on ? accent(dark) : track(dark));
    double knob_x = mini.x + (login_on ? 13.0 : 2.0) + 6.5;
    double knob_y = mini.y + 2.0 + 6.5;
    draw_knob(cr, knob_x, knob_y, 6.5);

    WfRect logs = l->logs;
    gboolean logs_hover = st != NULL && st->hover == WF_CTRL_LOGS;
    fill_stroke_rounded(cr, logs.x, logs.y, logs.w, logs.h, 17.0,
                        logs_hover ? card_strong(dark) : card(dark), card_border(dark), 1.0);
    draw_icon_doc(cr, logs.x + logs.w / 2.0, logs.y + logs.h / 2.0, 15.0, ink(dark));

    WfRect quit = l->quit;
    gboolean quit_hover = st != NULL && st->hover == WF_CTRL_QUIT;
    fill_stroke_rounded(cr, quit.x, quit.y, quit.w, quit.h, 17.0,
                        quit_hover ? card_strong(dark) : card(dark), card_border(dark), 1.0);
    draw_text(cr, "Quit", 12.0, PANGO_WEIGHT_SEMIBOLD, ink(dark), quit.x, quit.y + 9.0,
              quit.w, PANGO_ALIGN_CENTER, FALSE, FALSE, -0.1, FALSE);
}

static void draw_focus_ring(cairo_t *cr, int dark, const WfLayout *l, const WfDrawState *st) {
    if (st == NULL || st->focus < 0) {
        return;
    }
    WfRect r;
    if (!wf_control_rect(l, st->focus, &r)) {
        return;
    }
    double radius = 17.0;
    switch (st->focus) {
        case WF_CTRL_SCAN:
        case WF_CTRL_RECONNECT: radius = 26.0; break;
        case WF_CTRL_AUTO: radius = 22.0; break;
        case WF_CTRL_LOCATION: radius = 20.0; break;
        default: radius = 17.0; break;
    }
    rounded_rect_path(cr, r.x - 2.0, r.y - 2.0, r.w + 4.0, r.h + 4.0, radius + 2.0);
    set_source(cr, with_alpha(ink(dark), 0.55));
    cairo_set_line_width(cr, 4.0);
    cairo_stroke(cr);
    rounded_rect_path(cr, r.x - 2.0, r.y - 2.0, r.w + 4.0, r.h + 4.0, radius + 2.0);
    set_source(cr, accent(dark));
    cairo_set_line_width(cr, 1.8);
    cairo_stroke(cr);
}

void wf_draw_content(cairo_t *cr, const WfUiModel *m, const WfLayout *layout,
                     int dark, const WfDrawState *state) {
    ensure_draw_init();
    draw_topline(cr, dark, m, layout);
    if (layout->live) {
        draw_live(cr, dark, m, layout, state);
    } else {
        draw_permission(cr, dark, m, layout, state);
    }
    draw_notice(cr, dark, m, layout);
    draw_footer(cr, dark, m, layout, state);
    draw_focus_ring(cr, dark, layout, state);
}

/* MARK: - Panel, shadow, offscreen window */

static void box_blur_alpha(unsigned char *data, int w, int h, int stride, int radius) {
    if (radius <= 0 || w <= 0 || h <= 0) {
        return;
    }
    unsigned char *tmp = g_malloc((size_t)w * (size_t)h);
    int win = radius * 2 + 1;
    for (int y = 0; y < h; y++) {
        const unsigned char *row = data + y * stride;
        int sum = 0;
        for (int x = 0; x < w; x++) {
            int add = x + radius < w ? row[x + radius] : 0;
            int sub = x - radius - 1 >= 0 ? row[x - radius - 1] : 0;
            sum += add - sub;
            tmp[y * w + x] = (unsigned char)(sum / win);
        }
    }
    for (int x = 0; x < w; x++) {
        int sum = 0;
        for (int y = 0; y < h; y++) {
            int add = y + radius < h ? tmp[(y + radius) * w + x] : 0;
            int sub = y - radius - 1 >= 0 ? tmp[(y - radius - 1) * w + x] : 0;
            sum += add - sub;
            data[y * stride + x] = (unsigned char)(sum / win);
        }
    }
    g_free(tmp);
}

static void draw_panel_shadow(cairo_t *cr, double total_w, double total_h,
                              double px, double py, double pw, double ph,
                              double radius, double blur, double offset_y,
                              double opacity) {
    int iw = (int)ceil(total_w);
    int ih = (int)ceil(total_h);
    if (iw <= 0 || ih <= 0) {
        return;
    }
    cairo_surface_t *surf = cairo_image_surface_create(CAIRO_FORMAT_A8, iw, ih);
    cairo_t *sc = cairo_create(surf);
    rounded_rect_path(sc, px, py + offset_y, pw, ph, radius);
    cairo_set_source_rgba(sc, 0, 0, 0, 1);
    cairo_fill(sc);
    cairo_destroy(sc);
    cairo_surface_flush(surf);
    unsigned char *data = cairo_image_surface_get_data(surf);
    int stride = cairo_image_surface_get_stride(surf);
    int r = (int)lround(blur * 0.55);
    if (r < 1) r = 1;
    for (int pass = 0; pass < 2; pass++) {
        box_blur_alpha(data, iw, ih, stride, r);
        box_blur_alpha(data, iw, ih, stride, r > 2 ? r / 2 : 1);
    }
    cairo_surface_mark_dirty(surf);
    cairo_save(cr);
    cairo_set_source_rgba(cr, 0, 0, 0, opacity);
    cairo_mask_surface(cr, surf, 0, 0);
    cairo_restore(cr);
    cairo_surface_destroy(surf);
}

void wf_draw_window(cairo_t *cr, const WfUiModel *m, const WfLayout *layout,
                    int dark, double margin, gboolean composited,
                    const WfDrawState *state) {
    ensure_draw_init();
    double pw = layout->width;
    double ph = layout->height;
    double total_w = pw + 2.0 * margin;
    double total_h = ph + 2.0 * margin;

    if (composited) {
        draw_panel_shadow(cr, total_w, total_h, margin, margin, pw, ph, 28.0,
                          14.0, 3.0, dark ? 0.30 : 0.14);
        fill_rounded(cr, margin, margin, pw, ph, 28.0, panel_bg(dark));
        stroke_rounded(cr, margin, margin, pw, ph, 28.0,
                       dark ? rgba(255, 255, 255, 0.07) : rgba(255, 255, 255, 0.55), 0.5);
        cairo_save(cr);
        cairo_translate(cr, margin, margin);
        wf_draw_content(cr, m, layout, dark, state);
        cairo_restore(cr);
    } else {
        cairo_save(cr);
        cairo_rectangle(cr, 0, 0, total_w, total_h);
        set_source(cr, panel_bg(dark));
        cairo_fill(cr);
        wf_draw_content(cr, m, layout, dark, state);
        cairo_restore(cr);
    }
}

/* MARK: - Status notifier icon */

cairo_surface_t *wf_draw_status_icon(int pixel_size, gboolean dark) {
    (void)dark; /* Theme-independent: dark outline + light core suits any panel. */
    if (pixel_size < 1) {
        pixel_size = 16;
    }
    cairo_surface_t *surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pixel_size, pixel_size);
    cairo_t *cr = cairo_create(surf);
    cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    cairo_scale(cr, (double)pixel_size / 16.0, (double)pixel_size / 16.0);
    WfColor outline = rgba(9, 22, 24, 1);
    WfColor core = rgba(244, 255, 252, 1);
    static const double heights[3] = { 4.5, 7.8, 11.2 };
    static const double centers[3] = { 2.8, 8.0, 13.2 };
    double base_y = 13.7;
    for (int i = 0; i < 3; i++) {
        double h = heights[i];
        /* Dark outline (outer) then light core (inner): legible on both a
         * white/light panel and a dark panel with no icon-theme files. */
        rounded_rect_path(cr, centers[i] - 2.1, base_y + 0.9 - (h + 1.8), 4.2, h + 1.8, 2.1);
        set_source(cr, outline);
        cairo_fill(cr);
        rounded_rect_path(cr, centers[i] - 1.1, base_y - h, 2.2, h, 1.1);
        set_source(cr, core);
        cairo_fill(cr);
    }
    cairo_destroy(cr);
    return surf;
}

#ifdef WF_UI_DEBUG_HOOKS
int wf_ui_test_text_fits(const char *text, double px, int weight, double kern,
                         double width) {
    ensure_draw_init();
    if (text == NULL) {
        return 0;
    }
    PangoLayout *layout = make_layout(g_measure_ctx, text, px, weight, kern, FALSE,
                                      width, PANGO_ALIGN_CENTER, FALSE, TRUE, NULL);
    gboolean fits = !pango_layout_is_ellipsized(layout);
    g_object_unref(layout);
    return fits ? 1 : 0;
}
#endif
