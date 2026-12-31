/* Direct2D/DirectWrite renderer for the Whyfy popover and tray icon.
 *
 * Direct2D is used instead of GDI for antialiased rounded paths, gradients,
 * opacity and DirectWrite text layout (ellipsis trimming, word wrapping, font
 * fallback for non-Latin SSIDs), all with one vector drawing path that renders
 * both to the layered window bitmap and to offscreen test snapshots. */
#include "ui_render.h"

#include "ui_d2d.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

struct WfSurface {
    int w;
    int h;
    float dpi;
    IWICBitmap *bitmap;
    ID2D1RenderTarget *rt;
    uint32_t *pixels;
};

static ID2D1Factory *g_d2d = NULL;
static IDWriteFactory *g_dwrite = NULL;
static IWICImagingFactory *g_wic = NULL;
static ID2D1StrokeStyle *g_round_stroke = NULL;

#ifdef WF_UI_TEST
static int g_clip_violations = 0;
static char g_clip_note[256];
static char g_list_note[64];

void wf_render_debug_reset_clip(void) {
    g_clip_violations = 0;
    g_clip_note[0] = 0;
    g_list_note[0] = 0;
}

int wf_render_debug_clip_violations(void) { return g_clip_violations; }

const char *wf_render_debug_clip_note(void) { return g_clip_note; }

const char *wf_render_debug_list_note(void) { return g_list_note; }

static void debug_check_overhang(IDWriteTextLayout *layout, const char *where, WfRect rect,
                                 float horizontal_tolerance) {
    DWRITE_OVERHANG_METRICS ov;
    memset(&ov, 0, sizeof(ov));
    if (FAILED(layout->lpVtbl->GetOverhangMetrics(layout, &ov))) {
        g_clip_violations++;
        if (g_clip_note[0] == 0) {
            snprintf(g_clip_note, sizeof(g_clip_note), "%s GetOverhangMetrics failed", where);
        }
        return;
    }
    if (ov.left > horizontal_tolerance || ov.right > horizontal_tolerance ||
        ov.top > 0.75f || ov.bottom > 0.75f) {
        g_clip_violations++;
        if (g_clip_note[0] == 0) {
            snprintf(g_clip_note, sizeof(g_clip_note),
                     "%s box %.1fx%.1f overhang l=%.2f t=%.2f r=%.2f b=%.2f",
                     where, rect.w, rect.h, ov.left, ov.top, ov.right, ov.bottom);
        }
    }
}

/* Check the real ink box of a single-line layout against the line's rect, so
 * tall scripts (Thai, Devanagari, Tibetan, Arabic) cannot spill into the line
 * below even when their fallback font has taller ascent/descent metrics. */
static void debug_check_ink_in_rect(IDWriteTextLayout *layout, const char *where, WfRect rect,
                                    float origin_y, float horizontal_tolerance) {
    DWRITE_TEXT_METRICS metrics;
    DWRITE_OVERHANG_METRICS ov;
    memset(&metrics, 0, sizeof(metrics));
    memset(&ov, 0, sizeof(ov));
    if (FAILED(layout->lpVtbl->GetMetrics(layout, &metrics)) ||
        FAILED(layout->lpVtbl->GetOverhangMetrics(layout, &ov))) {
        g_clip_violations++;
        if (g_clip_note[0] == 0) {
            snprintf(g_clip_note, sizeof(g_clip_note), "%s text metrics failed", where);
        }
        return;
    }
    float ink_top = origin_y + metrics.top - ov.top;
    float ink_bottom = origin_y + metrics.top + metrics.height + ov.bottom;
    if (ov.left > horizontal_tolerance || ov.right > horizontal_tolerance ||
        ink_top < rect.y - 0.75f || ink_bottom > rect.y + rect.h + 0.75f) {
        g_clip_violations++;
        if (g_clip_note[0] == 0) {
            snprintf(g_clip_note, sizeof(g_clip_note),
                     "%s box %.1fx%.1f ink y=%.2f..%.2f overhang l=%.2f r=%.2f",
                     where, rect.w, rect.h, ink_top, ink_bottom, ov.left, ov.right);
        }
    }
}
#endif

static D2D1_COLOR_F d2c(WfColor c) {
    D2D1_COLOR_F out = {c.r, c.g, c.b, c.a};
    return out;
}

static WfColor wf_rgba(float r, float g, float b, float a) {
    WfColor c = {r / 255.0f, g / 255.0f, b / 255.0f, a};
    return c;
}

static D2D1_RECT_F d2rect(WfRect r) {
    D2D1_RECT_F out = {r.x, r.y, r.x + r.w, r.y + r.h};
    return out;
}

static WfRect rect_inset(WfRect r, float d) {
    WfRect out = {r.x + d, r.y + d, r.w - 2.0f * d, r.h - 2.0f * d};
    return out;
}

static int rect_empty(WfRect r) {
    return r.w <= 0.01f || r.h <= 0.01f;
}

int wf_render_init(void) {
    if (g_d2d != NULL && g_dwrite != NULL && g_wic != NULL) return 1;
    if (g_d2d == NULL) {
        if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &WF_IID_ID2D1Factory, NULL,
                                     (void **)&g_d2d))) {
            g_d2d = NULL;
        }
    }
    if (g_dwrite == NULL) {
        if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, &WF_IID_IDWriteFactory,
                                       (IUnknown **)&g_dwrite))) {
            g_dwrite = NULL;
        }
    }
    if (g_wic == NULL) {
        if (FAILED(CoCreateInstance(&WF_CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                                    &WF_IID_IWICImagingFactory, (void **)&g_wic))) {
            g_wic = NULL;
        }
    }
    if (g_d2d == NULL || g_dwrite == NULL || g_wic == NULL || g_round_stroke == NULL) {
        if (g_d2d != NULL && g_round_stroke == NULL) {
            D2D1_STROKE_STYLE_PROPERTIES sp;
            memset(&sp, 0, sizeof(sp));
            sp.startCap = D2D1_CAP_STYLE_ROUND;
            sp.endCap = D2D1_CAP_STYLE_ROUND;
            sp.dashCap = D2D1_CAP_STYLE_ROUND;
            sp.lineJoin = D2D1_LINE_JOIN_ROUND;
            sp.miterLimit = 10.0f;
            sp.dashStyle = D2D1_DASH_STYLE_SOLID;
            g_d2d->lpVtbl->CreateStrokeStyle(g_d2d, &sp, NULL, 0, &g_round_stroke);
        }
        if (g_d2d == NULL || g_dwrite == NULL || g_wic == NULL || g_round_stroke == NULL) {
            wf_render_shutdown();
            return 0;
        }
    }
    return 1;
}

void wf_render_shutdown(void) {
    if (g_round_stroke) { g_round_stroke->lpVtbl->Release(g_round_stroke); g_round_stroke = NULL; }
    if (g_dwrite) { g_dwrite->lpVtbl->Release(g_dwrite); g_dwrite = NULL; }
    if (g_d2d) { g_d2d->lpVtbl->Release(g_d2d); g_d2d = NULL; }
    if (g_wic) { g_wic->lpVtbl->Release(g_wic); g_wic = NULL; }
}

/* ---- Brush/path helpers ---------------------------------------------- */

static ID2D1SolidColorBrush *make_brush(ID2D1RenderTarget *rt, WfColor c) {
    ID2D1SolidColorBrush *brush = NULL;
    D2D1_COLOR_F col = d2c(c);
    if (FAILED(rt->lpVtbl->CreateSolidColorBrush(rt, &col, NULL, &brush))) return NULL;
    return brush;
}

static void fill_rr(ID2D1RenderTarget *rt, WfRect r, float radius, WfColor c) {
    if (c.a <= 0.0f || rect_empty(r)) return;
    ID2D1SolidColorBrush *b = make_brush(rt, c);
    if (!b) return;
    float maxr = (r.w < r.h ? r.w : r.h) / 2.0f;
    if (radius > maxr) radius = maxr;
    if (radius < 0.0f) radius = 0.0f;
    D2D1_ROUNDED_RECT rr = {d2rect(r), radius, radius};
    rt->lpVtbl->FillRoundedRectangle(rt, &rr, (ID2D1Brush *)b);
    b->lpVtbl->Release(b);
}

static void stroke_rr(ID2D1RenderTarget *rt, WfRect r, float radius, WfColor c, float width) {
    if (c.a <= 0.0f || width <= 0.0f || rect_empty(r)) return;
    ID2D1SolidColorBrush *b = make_brush(rt, c);
    if (!b) return;
    float maxr = (r.w < r.h ? r.w : r.h) / 2.0f;
    if (radius > maxr) radius = maxr;
    if (radius < 0.0f) radius = 0.0f;
    D2D1_ROUNDED_RECT rr = {d2rect(r), radius, radius};
    rt->lpVtbl->DrawRoundedRectangle(rt, &rr, (ID2D1Brush *)b, width, NULL);
    b->lpVtbl->Release(b);
}

static void fill_stroke_rr(ID2D1RenderTarget *rt, WfRect r, float radius, WfColor fill,
                           WfColor stroke, float width) {
    fill_rr(rt, r, radius, fill);
    stroke_rr(rt, r, radius, stroke, width);
}

static void fill_circle(ID2D1RenderTarget *rt, float cx, float cy, float radius, WfColor c) {
    if (c.a <= 0.0f || radius <= 0.0f) return;
    ID2D1SolidColorBrush *b = make_brush(rt, c);
    if (!b) return;
    D2D1_ELLIPSE e = {{cx, cy}, radius, radius};
    rt->lpVtbl->FillEllipse(rt, &e, (ID2D1Brush *)b);
    b->lpVtbl->Release(b);
}

static void fill_stroke_circle(ID2D1RenderTarget *rt, float cx, float cy, float radius,
                               WfColor fill, WfColor stroke, float width) {
    if (fill.a > 0.0f) fill_circle(rt, cx, cy, radius, fill);
    if (stroke.a > 0.0f && width > 0.0f) {
        ID2D1SolidColorBrush *b = make_brush(rt, stroke);
        if (b) {
            D2D1_ELLIPSE e = {{cx, cy}, radius, radius};
            rt->lpVtbl->DrawEllipse(rt, &e, (ID2D1Brush *)b, width, NULL);
            b->lpVtbl->Release(b);
        }
    }
}

static void fill_gradient_rr(ID2D1RenderTarget *rt, WfRect r, float radius, WfColor ca, WfColor cb) {
    if (rect_empty(r)) return;
    D2D1_GRADIENT_STOP stops[2];
    stops[0].position = 0.0f;
    stops[0].color = d2c(ca);
    stops[1].position = 1.0f;
    stops[1].color = d2c(cb);
    ID2D1GradientStopCollection *collection = NULL;
    if (FAILED(rt->lpVtbl->CreateGradientStopCollection(rt, stops, 2, D2D1_GAMMA_2_2,
                                                         D2D1_EXTEND_MODE_CLAMP, &collection))) {
        return;
    }
    D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES props;
    props.startPoint.x = r.x;
    props.startPoint.y = r.y;
    props.endPoint.x = r.x + r.w;
    props.endPoint.y = r.y + r.h;
    ID2D1LinearGradientBrush *b = NULL;
    if (SUCCEEDED(rt->lpVtbl->CreateLinearGradientBrush(rt, &props, NULL, collection, &b))) {
        float maxr = (r.w < r.h ? r.w : r.h) / 2.0f;
        if (radius > maxr) radius = maxr;
        if (radius < 0.0f) radius = 0.0f;
        D2D1_ROUNDED_RECT rr = {d2rect(r), radius, radius};
        rt->lpVtbl->FillRoundedRectangle(rt, &rr, (ID2D1Brush *)b);
        b->lpVtbl->Release(b);
    }
    collection->lpVtbl->Release(collection);
}

static void fill_gradient_circle(ID2D1RenderTarget *rt, float cx, float cy, float radius,
                                 WfColor ca, WfColor cb) {
    if (radius <= 0.0f) return;
    D2D1_GRADIENT_STOP stops[2];
    stops[0].position = 0.0f;
    stops[0].color = d2c(ca);
    stops[1].position = 1.0f;
    stops[1].color = d2c(cb);
    ID2D1GradientStopCollection *collection = NULL;
    if (FAILED(rt->lpVtbl->CreateGradientStopCollection(rt, stops, 2, D2D1_GAMMA_2_2,
                                                         D2D1_EXTEND_MODE_CLAMP, &collection))) {
        return;
    }
    D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES props;
    props.startPoint.x = cx - radius * 0.7f;
    props.startPoint.y = cy - radius * 0.7f;
    props.endPoint.x = cx + radius * 0.8f;
    props.endPoint.y = cy + radius * 0.8f;
    ID2D1LinearGradientBrush *b = NULL;
    if (SUCCEEDED(rt->lpVtbl->CreateLinearGradientBrush(rt, &props, NULL, collection, &b))) {
        D2D1_ELLIPSE e = {{cx, cy}, radius, radius};
        rt->lpVtbl->FillEllipse(rt, &e, (ID2D1Brush *)b);
        b->lpVtbl->Release(b);
    }
    collection->lpVtbl->Release(collection);
}

static void draw_line(ID2D1RenderTarget *rt, float x1, float y1, float x2, float y2,
                      WfColor c, float width) {
    ID2D1SolidColorBrush *b = make_brush(rt, c);
    if (!b) return;
    rt->lpVtbl->DrawLine(rt, (D2D1_POINT_2F){x1, y1}, (D2D1_POINT_2F){x2, y2}, (ID2D1Brush *)b, width, NULL);
    b->lpVtbl->Release(b);
}

static void draw_polyline(ID2D1RenderTarget *rt, const float *pts, int count, int closed,
                          WfColor c, float width) {
    if (!pts || count < 2) return;
    ID2D1PathGeometry *geo = NULL;
    if (FAILED(g_d2d->lpVtbl->CreatePathGeometry(g_d2d, &geo))) return;
    ID2D1GeometrySink *sink = NULL;
    if (FAILED(geo->lpVtbl->Open(geo, &sink))) {
        geo->lpVtbl->Release(geo);
        return;
    }
    sink->lpVtbl->BeginFigure(sink, (D2D1_POINT_2F){pts[0], pts[1]}, D2D1_FIGURE_BEGIN_HOLLOW);
    for (int i = 1; i < count; i++) {
        sink->lpVtbl->AddLine(sink, (D2D1_POINT_2F){pts[i * 2], pts[i * 2 + 1]});
    }
    sink->lpVtbl->EndFigure(sink, closed ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN);
    sink->lpVtbl->Close(sink);
    sink->lpVtbl->Release(sink);
    ID2D1SolidColorBrush *b = make_brush(rt, c);
    if (b) {
        rt->lpVtbl->DrawGeometry(rt, (ID2D1Geometry *)geo, (ID2D1Brush *)b, width, g_round_stroke);
        b->lpVtbl->Release(b);
    }
    geo->lpVtbl->Release(geo);
}

static void fill_polygon(ID2D1RenderTarget *rt, const float *pts, int count, WfColor c) {
    if (!pts || count < 3 || c.a <= 0.0f) return;
    ID2D1PathGeometry *geo = NULL;
    if (FAILED(g_d2d->lpVtbl->CreatePathGeometry(g_d2d, &geo))) return;
    ID2D1GeometrySink *sink = NULL;
    if (FAILED(geo->lpVtbl->Open(geo, &sink))) {
        geo->lpVtbl->Release(geo);
        return;
    }
    sink->lpVtbl->BeginFigure(sink, (D2D1_POINT_2F){pts[0], pts[1]}, D2D1_FIGURE_BEGIN_FILLED);
    for (int i = 1; i < count; i++) {
        sink->lpVtbl->AddLine(sink, (D2D1_POINT_2F){pts[i * 2], pts[i * 2 + 1]});
    }
    sink->lpVtbl->EndFigure(sink, D2D1_FIGURE_END_CLOSED);
    sink->lpVtbl->Close(sink);
    sink->lpVtbl->Release(sink);
    ID2D1SolidColorBrush *b = make_brush(rt, c);
    if (b) {
        rt->lpVtbl->FillGeometry(rt, (ID2D1Geometry *)geo, (ID2D1Brush *)b, NULL);
        b->lpVtbl->Release(b);
    }
    geo->lpVtbl->Release(geo);
}

/* ---- Text ------------------------------------------------------------ */

static DWRITE_FONT_WEIGHT font_weight(int weight) {
    switch (weight) {
        case 3: return DWRITE_FONT_WEIGHT_BOLD;
        case 2: return DWRITE_FONT_WEIGHT_SEMI_BOLD;
        case 1: return DWRITE_FONT_WEIGHT_MEDIUM;
        default: return DWRITE_FONT_WEIGHT_NORMAL;
    }
}

static IDWriteTextFormat *make_text_format(float size, int weight, int center, int wrap) {
    IDWriteTextFormat *fmt = NULL;
    if (!g_dwrite) return NULL;
    if (FAILED(g_dwrite->lpVtbl->CreateTextFormat(g_dwrite, L"Segoe UI", NULL,
                                                  font_weight(weight), DWRITE_FONT_STYLE_NORMAL,
                                                  DWRITE_FONT_STRETCH_NORMAL, size, L"", &fmt))) {
        return NULL;
    }
    fmt->lpVtbl->SetTextAlignment(fmt, center ? DWRITE_TEXT_ALIGNMENT_CENTER : DWRITE_TEXT_ALIGNMENT_LEADING);
    fmt->lpVtbl->SetParagraphAlignment(fmt, DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    fmt->lpVtbl->SetWordWrapping(fmt, wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
    return fmt;
}

static float measure_wide(const uint16_t *w, size_t n, float size, int weight) {
    if (!w || n == 0) return 0.0f;
    IDWriteTextFormat *fmt = make_text_format(size, weight, 0, 0);
    if (!fmt) return (float)n * size * 0.55f;
    IDWriteTextLayout *layout = NULL;
    float width = 0.0f;
    if (SUCCEEDED(g_dwrite->lpVtbl->CreateTextLayout(g_dwrite, (const WCHAR *)w, (UINT32)n, fmt,
                                                     2000.0f, 200.0f, &layout))) {
        DWRITE_TEXT_METRICS metrics;
        memset(&metrics, 0, sizeof(metrics));
        if (SUCCEEDED(layout->lpVtbl->GetMetrics(layout, &metrics))) {
            width = metrics.widthIncludingTrailingWhitespace;
        }
        layout->lpVtbl->Release(layout);
    }
    fmt->lpVtbl->Release(fmt);
    return width;
}

float wf_measure_text(const char *utf8, float size, int weight) {
    if (!utf8 || utf8[0] == '\0' || !g_dwrite) return 0.0f;
    size_t units = 0;
    uint16_t *w = wf_utf8_to_utf16(utf8, strlen(utf8), &units);
    if (!w) return 0.0f;
    float width = measure_wide(w, units, size, weight);
    free(w);
    return ceilf(width);
}

float wf_paragraph_height(const char *utf8, float size, int weight, float width) {
    if (!utf8 || utf8[0] == '\0' || !g_dwrite) return 0.0f;
    size_t units = 0;
    uint16_t *w = wf_utf8_to_utf16(utf8, strlen(utf8), &units);
    if (!w) return 0.0f;
    IDWriteTextFormat *fmt = make_text_format(size, weight, 1, 1);
    if (!fmt) {
        free(w);
        return size * 1.4f;
    }
    float height = size * 1.4f;
    IDWriteTextLayout *layout = NULL;
    if (SUCCEEDED(g_dwrite->lpVtbl->CreateTextLayout(g_dwrite, (const WCHAR *)w, (UINT32)units, fmt,
                                                     width, 10000.0f, &layout))) {
        DWRITE_TEXT_METRICS metrics;
        memset(&metrics, 0, sizeof(metrics));
        if (SUCCEEDED(layout->lpVtbl->GetMetrics(layout, &metrics))) {
            height = metrics.height;
        }
        layout->lpVtbl->Release(layout);
    }
    fmt->lpVtbl->Release(fmt);
    free(w);
    return ceilf(height);
}

static float measure_wfstr(const WfStr *s, float size, int weight) {
    if (!s || !s->data || s->len == 0) return 0.0f;
    char *tmp = (char *)malloc(s->len + 1);
    if (!tmp) return 0.0f;
    memcpy(tmp, s->data, s->len);
    tmp[s->len] = '\0';
    float w = wf_measure_text(tmp, size, weight);
    free(tmp);
    return w;
}

/* Build a no-wrap, ellipsis-trimmed single-line layout with generous height so
 * the line's true ink bounds can be measured before drawing. */
static IDWriteTextLayout *make_line_layout(const uint16_t *w, size_t units, float size,
                                           int weight, int center, float width,
                                           IDWriteTextFormat **fmt_out,
                                           IDWriteInlineObject **sign_out) {
    *fmt_out = NULL;
    *sign_out = NULL;
    IDWriteTextFormat *fmt = make_text_format(size, weight, center, 0);
    if (!fmt) return NULL;
    (void)weight;
    IDWriteInlineObject *sign = NULL;
    DWRITE_TRIMMING tr;
    tr.granularity = DWRITE_TRIMMING_GRANULARITY_CHARACTER;
    tr.delimiter = 0;
    tr.delimiterCount = 0;
    if (SUCCEEDED(g_dwrite->lpVtbl->CreateEllipsisTrimmingSign(g_dwrite, fmt, &sign))) {
        fmt->lpVtbl->SetTrimming(fmt, &tr, sign);
    } else {
        fmt->lpVtbl->SetTrimming(fmt, &tr, NULL);
    }
    IDWriteTextLayout *layout = NULL;
    if (FAILED(g_dwrite->lpVtbl->CreateTextLayout(g_dwrite, (const WCHAR *)w, (UINT32)units, fmt,
                                                  width, 200.0f, &layout)) ||
        layout == NULL) {
        if (layout) layout->lpVtbl->Release(layout);
        if (sign) sign->lpVtbl->Release(sign);
        fmt->lpVtbl->Release(fmt);
        return NULL;
    }
    *fmt_out = fmt;
    *sign_out = sign;
    return layout;
}

/* Draw single-line text with ellipsis trimming in a design-unit rectangle.
 * DirectWrite reports a line's real ink bounds through metrics/overhang; tall
 * scripts (Thai, Devanagari, Tibetan, Arabic) can be much taller than Segoe
 * UI's Latin line box. Scale such lines down just enough to fit their box,
 * center the ink vertically in it, and clip vertically at the box edge so ink
 * never overlaps the line below. Horizontal clipping stays off so glyph side
 * bearings are never sliced. */
static void draw_text_box(ID2D1RenderTarget *rt, const WfStr *s, float size, int weight,
                          WfColor color, WfRect rect, int center, int trim) {
    if (!s || !s->data || s->len == 0 || rect_empty(rect) || color.a <= 0.0f) return;
    size_t units = 0;
    uint16_t *w = wf_utf8_to_utf16(s->data, s->len, &units);
    if (!w) return;
    (void)trim;
    float use_size = size;
    IDWriteTextFormat *fmt = NULL;
    IDWriteInlineObject *sign = NULL;
    IDWriteTextLayout *layout = NULL;
    DWRITE_TEXT_METRICS metrics;
    DWRITE_OVERHANG_METRICS ov;
    memset(&metrics, 0, sizeof(metrics));
    memset(&ov, 0, sizeof(ov));
    float ink_top = 0.0f;
    float ink_bottom = 0.0f;
    float ink_h = 0.0f;
    int have_metrics = 0;
    for (int attempt = 0; attempt < 4; attempt++) {
        layout = make_line_layout(w, units, use_size, weight, center, rect.w, &fmt, &sign);
        if (!layout) break;
        if (FAILED(layout->lpVtbl->GetMetrics(layout, &metrics)) ||
            FAILED(layout->lpVtbl->GetOverhangMetrics(layout, &ov))) {
            have_metrics = 0;
            break;
        }
        ink_top = metrics.top - ov.top;
        ink_bottom = metrics.top + metrics.height + ov.bottom;
        ink_h = ink_bottom - ink_top;
        have_metrics = 1;
        if (ink_h <= rect.h + 0.25f || attempt == 3) break;
        float next = size * (rect.h / ink_h);
        if (next < size * 0.5f) next = size * 0.5f;
        if (next >= use_size - 0.05f) break;
        layout->lpVtbl->Release(layout);
        layout = NULL;
        if (sign) sign->lpVtbl->Release(sign);
        sign = NULL;
        fmt->lpVtbl->Release(fmt);
        fmt = NULL;
        use_size = next;
    }
    if (layout) {
        float draw_y = rect.y;
        if (have_metrics && ink_h >= 0.0f) {
            draw_y = rect.y + (rect.h - ink_h) * 0.5f - ink_top;
        }
#ifdef WF_UI_TEST
        debug_check_ink_in_rect(layout, "text", rect, draw_y, 1.5f);
#endif
        ID2D1SolidColorBrush *b = make_brush(rt, color);
        if (b) {
            D2D1_RECT_F clip = {0.0f, rect.y - 0.5f, 10000.0f, rect.y + rect.h + 0.5f};
            rt->lpVtbl->PushAxisAlignedClip(rt, &clip, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            rt->lpVtbl->DrawTextLayout(rt, (D2D1_POINT_2F){rect.x, draw_y},
                                       layout, (ID2D1Brush *)b,
                                       D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
            rt->lpVtbl->PopAxisAlignedClip(rt);
            b->lpVtbl->Release(b);
        }
        layout->lpVtbl->Release(layout);
    }
    if (sign) sign->lpVtbl->Release(sign);
    if (fmt) fmt->lpVtbl->Release(fmt);
    free(w);
}

static float paragraph_units_height(const uint16_t *units, size_t count,
                                    IDWriteTextFormat *fmt, float width) {
    if (!g_dwrite || count == 0) return 0.0f;
    IDWriteTextLayout *layout = NULL;
    if (FAILED(g_dwrite->lpVtbl->CreateTextLayout(g_dwrite, (const WCHAR *)units, (UINT32)count,
                                                  fmt, width, 10000.0f, &layout))) {
        return 1e9f;
    }
    DWRITE_TEXT_METRICS metrics;
    memset(&metrics, 0, sizeof(metrics));
    if (FAILED(layout->lpVtbl->GetMetrics(layout, &metrics))) {
        layout->lpVtbl->Release(layout);
        return 1e9f;
    }
    layout->lpVtbl->Release(layout);
    return metrics.height;
}

/* Wrapped, centered paragraph. When the available height is capped (hostile
 * or very long permission text), truncate at a codepoint boundary and append
 * an ellipsis so no line is sliced in half by the clip box. */
static void draw_paragraph(ID2D1RenderTarget *rt, const WfStr *s, float size, int weight,
                           WfColor color, WfRect rect) {
    if (!s || !s->data || s->len == 0 || rect_empty(rect) || color.a <= 0.0f) return;
    size_t units = 0;
    uint16_t *w = wf_utf8_to_utf16(s->data, s->len, &units);
    if (!w) return;
    IDWriteTextFormat *fmt = make_text_format(size, weight, 1, 1);
    if (!fmt) {
        free(w);
        return;
    }
    const uint16_t *draw_w = w;
    size_t draw_units = units;
    uint16_t *truncated = NULL;
    float full_h = paragraph_units_height(w, units, fmt, rect.w);
    if (full_h > rect.h + 0.01f) {
        truncated = (uint16_t *)malloc((units + 2) * sizeof(uint16_t));
        size_t *bounds = (size_t *)malloc((units + 1) * sizeof(size_t));
        if (truncated && bounds) {
            size_t ncp = 0, i = 0;
            bounds[0] = 0;
            while (i < units) {
                i++;
                if (i < units && w[i - 1] >= 0xD800u && w[i - 1] <= 0xDBFFu &&
                    w[i] >= 0xDC00u && w[i] <= 0xDFFFu) {
                    i++;
                }
                bounds[++ncp] = i;
            }
            size_t lo = 0, hi = ncp;
            while (lo < hi) {
                size_t mid = lo + (hi - lo + 1) / 2;
                size_t k = bounds[mid];
                memcpy(truncated, w, k * sizeof(uint16_t));
                truncated[k] = 0x2026;
                float h = paragraph_units_height(truncated, k + 1, fmt, rect.w);
                if (h <= rect.h + 0.01f) lo = mid;
                else hi = mid - 1;
            }
            size_t k = bounds[lo];
            memcpy(truncated, w, k * sizeof(uint16_t));
            truncated[k] = 0x2026;
            truncated[k + 1] = 0;
            draw_w = truncated;
            draw_units = k + 1;
        } else {
            free(truncated);
            truncated = NULL;
        }
        free(bounds);
    }
    IDWriteTextLayout *layout = NULL;
    if (SUCCEEDED(g_dwrite->lpVtbl->CreateTextLayout(g_dwrite, (const WCHAR *)draw_w,
                                                     (UINT32)draw_units, fmt,
                                                     rect.w, rect.h + 2.0f, &layout))) {
#ifdef WF_UI_TEST
        debug_check_overhang(layout, "paragraph", rect, 0.75f);
#endif
        ID2D1SolidColorBrush *b = make_brush(rt, color);
        if (b) {
            rt->lpVtbl->DrawTextLayout(rt, (D2D1_POINT_2F){rect.x, rect.y},
                                       layout, (ID2D1Brush *)b,
                                       D2D1_DRAW_TEXT_OPTIONS_CLIP |
                                           D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
            b->lpVtbl->Release(b);
        }
        layout->lpVtbl->Release(layout);
    }
    free(truncated);
    fmt->lpVtbl->Release(fmt);
    free(w);
}

static void draw_literal(ID2D1RenderTarget *rt, const char *utf8, float size, int weight,
                         WfColor color, WfRect rect, int center, int trim) {
    WfStr s;
    s.data = (char *)utf8;
    s.len = utf8 ? strlen(utf8) : 0;
    draw_text_box(rt, &s, size, weight, color, rect, center, trim);
}

/* ---- Icons ----------------------------------------------------------- */

static void draw_arc(ID2D1RenderTarget *rt, float cx, float cy, float radius, float a0deg,
                     float a1deg, WfColor color, float width) {
    enum { STEPS = 28 };
    float pts[2 * (STEPS + 1)];
    for (int i = 0; i <= STEPS; i++) {
        float a = (a0deg + (a1deg - a0deg) * (float)i / (float)STEPS) * (float)M_PI / 180.0f;
        pts[i * 2] = cx + cosf(a) * radius;
        pts[i * 2 + 1] = cy + sinf(a) * radius;
    }
    draw_polyline(rt, pts, STEPS + 1, 0, color, width);
}

static void draw_infinity(ID2D1RenderTarget *rt, float cx, float cy, float w, float h,
                          WfColor color, float stroke) {
    enum { N = 64 };
    float pts[2 * (N + 1)];
    for (int i = 0; i <= N; i++) {
        float t = (float)i / (float)N * 2.0f * (float)M_PI;
        float sn = sinf(t);
        float cs = cosf(t);
        float den = 1.0f + sn * sn;
        float x = cs / den;
        float y = (sn * cs / den) / 0.3536f;
        pts[i * 2] = cx + x * (w * 0.5f);
        pts[i * 2 + 1] = cy + y * (h * 0.29f);
    }
    draw_polyline(rt, pts, N + 1, 1, color, stroke);
}

static void draw_wifi(ID2D1RenderTarget *rt, float cx, float cy, float size, WfColor color) {
    float baseY = cy + size * 0.27f;
    float stroke = size * 0.095f;
    if (stroke < 1.5f) stroke = 1.5f;
    draw_arc(rt, cx, baseY, size * 0.27f, 225.0f, 315.0f, color, stroke);
    draw_arc(rt, cx, baseY, size * 0.49f, 225.0f, 315.0f, color, stroke);
    draw_arc(rt, cx, baseY, size * 0.71f, 225.0f, 315.0f, color, stroke);
    fill_circle(rt, cx, baseY, size * 0.085f, color);
}

static void draw_magnifier(ID2D1RenderTarget *rt, float cx, float cy, float size, WfColor color) {
    float r = size * 0.27f;
    float ox = cx - size * 0.07f;
    float oy = cy - size * 0.07f;
    float stroke = size * 0.11f;
    if (stroke < 1.6f) stroke = 1.6f;
    enum { N = 40 };
    float pts[2 * (N + 1)];
    for (int i = 0; i <= N; i++) {
        float a = (float)i / (float)N * 2.0f * (float)M_PI;
        pts[i * 2] = ox + cosf(a) * r;
        pts[i * 2 + 1] = oy + sinf(a) * r;
    }
    draw_polyline(rt, pts, N + 1, 1, color, stroke);
    float d = r * 0.78f;
    draw_line(rt, ox + d, oy + d, ox + r * 1.72f, oy + r * 1.72f, color, stroke);
}

static void arrow_head(ID2D1RenderTarget *rt, float x, float y, float dx, float dy,
                       float len, float half, WfColor color) {
    float mag = sqrtf(dx * dx + dy * dy);
    if (mag < 1e-5f) return;
    dx /= mag;
    dy /= mag;
    float nx = -dy, ny = dx;
    float pts[6] = {
        x + dx * len, y + dy * len,
        x - nx * half, y - ny * half,
        x + nx * half, y + ny * half,
    };
    fill_polygon(rt, pts, 3, color);
}

static void draw_reconnect(ID2D1RenderTarget *rt, float cx, float cy, float size, WfColor color) {
    float r = size * 0.33f;
    float stroke = size * 0.095f;
    if (stroke < 1.6f) stroke = 1.6f;
    draw_arc(rt, cx, cy, r, 205.0f, 325.0f, color, stroke);
    draw_arc(rt, cx, cy, r, 25.0f, 145.0f, color, stroke);
    for (int k = 0; k < 2; k++) {
        float a = (k == 0 ? 325.0f : 145.0f) * (float)M_PI / 180.0f;
        float px = cx + cosf(a) * r;
        float py = cy + sinf(a) * r;
        float tx = -sinf(a);
        float ty = cosf(a);
        arrow_head(rt, px, py, tx, ty, size * 0.16f, size * 0.11f, color);
    }
    /* Small centre dot like the two-arrow symbol's hub. */
    fill_circle(rt, cx, cy, size * 0.05f, color);
}

static void draw_location_arrow(ID2D1RenderTarget *rt, float cx, float cy, float size, WfColor color) {
    float pts[8] = {
        cx, cy - size * 0.37f,
        cx + size * 0.31f, cy + size * 0.35f,
        cx, cy + size * 0.18f,
        cx - size * 0.31f, cy + size * 0.35f,
    };
    fill_polygon(rt, pts, 4, color);
}

static void draw_arrow_right(ID2D1RenderTarget *rt, float cx, float cy, float size, WfColor color) {
    float w = size * 0.11f;
    if (w < 1.4f) w = 1.4f;
    draw_line(rt, cx - size * 0.34f, cy, cx + size * 0.34f, cy, color, w);
    draw_line(rt, cx + size * 0.10f, cy - size * 0.24f, cx + size * 0.34f, cy, color, w);
    draw_line(rt, cx + size * 0.10f, cy + size * 0.24f, cx + size * 0.34f, cy, color, w);
}

static void draw_power(ID2D1RenderTarget *rt, float cx, float cy, float size, WfColor color) {
    float stroke = size * 0.11f;
    if (stroke < 1.4f) stroke = 1.4f;
    draw_arc(rt, cx, cy + size * 0.03f, size * 0.34f, -55.0f, 235.0f, color, stroke);
    draw_line(rt, cx, cy - size * 0.42f, cx, cy - size * 0.02f, color, stroke);
}

static void draw_doc(ID2D1RenderTarget *rt, float cx, float cy, float size, WfColor color) {
    float stroke = size * 0.095f;
    if (stroke < 1.4f) stroke = 1.4f;
    WfRect page = {cx - size * 0.27f, cy - size * 0.35f, size * 0.54f, size * 0.70f};
    stroke_rr(rt, page, size * 0.08f, color, stroke);
    draw_line(rt, cx - size * 0.14f, cy - size * 0.12f, cx + size * 0.14f, cy - size * 0.12f, color, stroke * 0.8f);
    draw_line(rt, cx - size * 0.14f, cy + size * 0.02f, cx + size * 0.14f, cy + size * 0.02f, color, stroke * 0.8f);
    draw_line(rt, cx - size * 0.14f, cy + size * 0.16f, cx + size * 0.04f, cy + size * 0.16f, color, stroke * 0.8f);
}

static void draw_bars(ID2D1RenderTarget *rt, float cx, float baseY, int active, WfColor on,
                      WfColor off) {
    float heights[4] = {5.0f, 8.0f, 11.0f, 14.0f};
    float barW = 2.5f, gap = 2.0f;
    float totalW = 4.0f * barW + 3.0f * gap;
    float startX = cx - totalW * 0.5f;
    for (int i = 0; i < 4; i++) {
        float h = heights[i];
        WfRect r = {startX + (float)i * (barW + gap), baseY - h, barW, h};
        fill_rr(rt, r, 1.25f, i < active ? on : off);
    }
}

/* ---- Theme helpers --------------------------------------------------- */

static WfColor with_alpha(WfColor c, float a) {
    c.a *= a;
    return c;
}

/* ---- Popover drawing ------------------------------------------------- */


static void draw_sparkline(ID2D1RenderTarget *rt, WfRect rect, const WfModel *m, WfColor color) {
    if (!m->spark || m->spark_count == 0) return;
    size_t cap = m->spark_count > 512 ? 512 : m->spark_count;
    double *vals = (double *)malloc(cap * sizeof(double));
    if (!vals) return;
    size_t n = 0;
    double minV = 0.0, maxV = 0.0;
    for (size_t i = 0; i < cap; i++) {
        double v = m->spark[i];
        if (!isfinite(v)) continue;
        if (v < -1000000.0) v = -1000000.0;
        if (v > 1000000.0) v = 1000000.0;
        if (n == 0) {
            minV = maxV = v;
        } else {
            if (v < minV) minV = v;
            if (v > maxV) maxV = v;
        }
        vals[n++] = v;
    }
    if (n == 0) {
        free(vals);
        return;
    }
    double range = maxV - minV;
    if (!isfinite(range) || range < 0.001) {
        maxV = minV + 1.0;
        range = 1.0;
    }
    size_t count = n == 1 ? 2 : n;
    float *pts = (float *)malloc(count * 2 * sizeof(float));
    if (!pts) {
        free(vals);
        return;
    }
    for (size_t i = 0; i < count; i++) {
        double v = vals[n == 1 ? 0 : i];
        float x = rect.x + rect.w * (float)i / (float)(count - 1);
        float norm = (float)((v - minV) / range);
        if (!isfinite(norm)) norm = 0.0f;
        if (norm < 0.0f) norm = 0.0f;
        if (norm > 1.0f) norm = 1.0f;
        float y = (rect.y + rect.h) - 3.0f - norm * (rect.h - 6.0f);
        pts[i * 2] = x;
        pts[i * 2 + 1] = y;
    }
    free(vals);
    /* Area under the line. */
    float *area = (float *)malloc((count + 3) * 2 * sizeof(float));
    if (area) {
        for (size_t i = 0; i < count; i++) {
            area[i * 2] = pts[i * 2];
            area[i * 2 + 1] = pts[i * 2 + 1];
        }
        area[count * 2] = rect.x + rect.w;
        area[count * 2 + 1] = rect.y + rect.h;
        area[(count + 1) * 2] = rect.x;
        area[(count + 1) * 2 + 1] = rect.y + rect.h;
        fill_polygon(rt, area, (int)(count + 2), with_alpha(color, 0.16f));
        free(area);
    }
    draw_polyline(rt, pts, (int)count, 0, color, 1.8f);
    free(pts);
}

static void draw_topline(ID2D1RenderTarget *rt, const WfModel *m, const WfLayout *l,
                         const WfTheme *t) {
    WfRect line = l->topline;
    float orbR = 10.5f;
    float ocx = line.x + orbR;
    float ocy = line.y + line.h * 0.5f;
    fill_gradient_circle(rt, ocx, ocy, orbR, t->orb_a, t->orb_b);
    draw_infinity(rt, ocx, ocy, 12.0f, 12.0f, t->orb_fg, 1.7f);
    draw_literal(rt, "Whyfy", 13.5f, 2, t->ink, (WfRect){line.x + 28.0f, line.y + 1.5f, 140.0f, 18.0f},
                 0, 0);

    float tw = measure_wfstr(&m->chip, 10.0f, 2);
    float cw = 27.0f + tw;
    float ch = 21.0f;
    float cx = line.x + line.w - cw;
    float cy = line.y + 0.5f;
    WfColor textColor, bgColor;
    if (m->chip_tone == 1) {
        textColor = t->warm;
        bgColor = t->warm_soft;
    } else if (m->chip_tone == 2) {
        textColor = t->muted;
        bgColor = t->card;
    } else {
        textColor = t->accent;
        bgColor = t->accent_soft;
    }
    fill_rr(rt, (WfRect){cx, cy, cw, ch}, ch * 0.5f, bgColor);
    fill_circle(rt, cx + 10.0f, cy + ch * 0.5f, 3.0f, textColor);
    draw_text_box(rt, &m->chip, 10.0f, 2, textColor,
                  (WfRect){cx + 18.0f, cy + 4.0f, tw + 1.0f, 13.0f}, 0, 1);
}

static void draw_tile(ID2D1RenderTarget *rt, WfRect tile, WfControl ctrl, int alt,
                      const char *title, const char *sub, const WfModel *m, const WfTheme *t,
                      const WfInteraction *in) {
    int hover = in->hover == ctrl;
    int pressed = in->pressed == ctrl;
    WfColor fill;
    if (alt) {
        fill = hover ? t->card_strong : t->card;
    } else {
        fill = hover ? (t->dark ? wf_rgba(255, 255, 255, 0.11f) : wf_rgba(255, 255, 255, 0.92f))
                     : t->glass_strong;
    }
    if (pressed) fill = t->card_strong;
    fill_stroke_rr(rt, tile, 26.0f, fill, t->card_border, 1.0f);
    WfRect orb = {tile.x + 8.0f, tile.y + 11.0f, 38.0f, 38.0f};
    float ocx = orb.x + 19.0f, ocy = orb.y + 19.0f;
    if (alt) {
        fill_stroke_circle(rt, ocx, ocy, 19.0f, t->card_strong, t->card_border, 1.0f);
        draw_reconnect(rt, ocx, ocy, 19.0f, t->accent);
    } else {
        fill_gradient_circle(rt, ocx, ocy, 19.0f, t->orb_a, t->orb_b);
        draw_magnifier(rt, ocx, ocy, 19.0f, t->orb_fg);
    }
    float tx = tile.x + 55.0f;
    float tw = tile.x + tile.w - 10.0f - tx;
    draw_literal(rt, title, 13.0f, 2, t->ink, (WfRect){tx, tile.y + 14.0f, tw, 17.0f}, 0, 1);
    draw_literal(rt, sub, 10.5f, 1, t->muted, (WfRect){tx, tile.y + 31.0f, tw, 14.0f}, 0, 1);
    (void)m;
}

static void draw_toggle(ID2D1RenderTarget *rt, float x, float y, float w, float h, int on,
                        const WfTheme *t) {
    fill_rr(rt, (WfRect){x, y, w, h}, h * 0.5f, on ? t->accent : t->track);
    float knob = h - 4.0f;
    float kx = on ? x + w - 2.0f - knob : x + 2.0f;
    float ky = y + 2.0f;
    fill_circle(rt, kx + knob * 0.5f, ky + knob * 0.5f + 0.7f, knob * 0.5f,
                wf_rgba(0, 0, 0, 0.24f));
    fill_circle(rt, kx + knob * 0.5f, ky + knob * 0.5f, knob * 0.5f, wf_rgba(255, 255, 255, 1.0f));
}

static void draw_auto_card(ID2D1RenderTarget *rt, const WfModel *m, const WfLayout *l,
                           const WfTheme *t, const WfInteraction *in, int muted) {
    WfRect card = l->auto_card;
    int on = !muted && m->auto_on;
    int hover = !muted && in->hover == WF_CTRL_AUTO;
    int pressed = !muted && in->pressed == WF_CTRL_AUTO;
    fill_stroke_rr(rt, card, 22.0f, (hover || pressed) ? t->card_strong : t->card, t->card_border, 1.0f);
    WfRect orb = {card.x + 9.0f, card.y + 9.0f, 36.0f, 36.0f};
    float ocx = orb.x + 18.0f, ocy = orb.y + 18.0f;
    if (on) {
        fill_rr(rt, orb, 18.0f, t->accent_soft);
    } else {
        fill_stroke_circle(rt, ocx, ocy, 18.0f, t->card, t->card_border, 1.0f);
    }
    draw_infinity(rt, ocx, ocy, 19.0f, 19.0f, on ? t->accent : t->muted, 2.2f);
    float tx = card.x + 55.0f;
    float tw = (card.x + card.w - 11.0f - 42.0f - 10.0f) - tx;
    draw_literal(rt, "Auto switch", 13.0f, 2, t->ink, (WfRect){tx, card.y + 9.0f, tw, 17.0f}, 0, 1);
    if (muted) {
        draw_literal(rt, "Paused until Location access is allowed", 10.5f, 1, t->muted,
                     (WfRect){tx, card.y + 26.0f, tw, 14.0f}, 0, 1);
    } else {
        draw_text_box(rt, &m->auto_caption, 10.5f, 1, t->muted,
                      (WfRect){tx, card.y + 26.0f, tw, 14.0f}, 0, 1);
    }
    draw_toggle(rt, card.x + card.w - 11.0f - 42.0f, card.y + 14.0f, 42.0f, 26.0f, on, t);
}

static void ascii_upper(const WfStr *src, char **out, size_t *out_len) {
    *out = NULL;
    *out_len = 0;
    if (!src || !src->data || src->len == 0) return;
    char *p = (char *)malloc(src->len + 1);
    if (!p) return;
    for (size_t i = 0; i < src->len; i++) {
        unsigned char c = (unsigned char)src->data[i];
        if (c >= 'a' && c <= 'z') c = (unsigned char)(c - 'a' + 'A');
        p[i] = (char)c;
    }
    p[src->len] = '\0';
    *out = p;
    *out_len = src->len;
}

static void draw_net_list(ID2D1RenderTarget *rt, const WfModel *m, const WfLayout *l,
                          const WfTheme *t) {
    if (!l->show_list || rect_empty(l->list)) return;
    WfRect list = l->list;
    fill_stroke_rr(rt, list, 22.0f, t->card, t->card_border, 1.0f);
    if (m->row_count == 0) {
        draw_literal(rt, "No saved networks nearby", 11.5f, 1, t->muted,
                     (WfRect){list.x + 12.0f, list.y + 20.0f, list.w - 24.0f, 16.0f}, 1, 1);
        return;
    }
    size_t shown = l->visible_rows;
    if (shown > m->row_count) shown = m->row_count;
    for (size_t i = 0; i < shown; i++) {
        const WfRow *row = &m->rows[i];
        WfRect r = {list.x + 4.0f, list.y + 4.0f + (float)i * 44.0f, list.w - 8.0f, 42.0f};
        if (i > 0) {
            draw_line(rt, list.x + 44.0f, r.y - 1.5f, list.x + list.w - 10.0f, r.y - 1.5f,
                      t->hairline, 1.0f);
        }
        if (row->best) {
            fill_rr(rt, r, 18.0f, t->accent_soft);
        } else if (row->current) {
            fill_rr(rt, r, 18.0f, t->card_strong);
        }
        WfRect orb = {r.x + 6.0f, r.y + 6.0f, 30.0f, 30.0f};
        float ocx = orb.x + 15.0f, ocy = orb.y + 15.0f;
        WfColor barOn, barOff;
        if (row->tone == 1) {
            fill_gradient_circle(rt, ocx, ocy, 15.0f, t->orb_a, t->orb_b);
            barOn = t->orb_fg;
            barOff = with_alpha(t->orb_fg, 0.22f);
        } else {
            fill_stroke_circle(rt, ocx, ocy, 15.0f, t->card_strong, t->card_border, 1.0f);
            barOn = row->tone == 2 ? t->warm : t->muted;
            barOff = with_alpha(barOn, 0.22f);
        }
        draw_bars(rt, ocx, orb.y + 22.0f, row->bars, barOn, barOff);

        float mainX = r.x + 46.0f;
        float rw = measure_wfstr(&row->rssi, 12.0f, 2);
        float uw = measure_wfstr(&row->rssi_unit, 9.5f, 2);
        float rssiW = rw + (uw > 0.0f ? 2.0f + uw : 0.0f);
        float rx = r.x + r.w - 8.0f - rssiW;
        draw_text_box(rt, &row->rssi, 12.0f, 2, t->ink, (WfRect){rx, r.y + 13.0f, rw + 1.0f, 16.0f}, 0, 0);
        if (uw > 0.0f) {
            draw_text_box(rt, &row->rssi_unit, 9.5f, 2, t->faint,
                          (WfRect){rx + rw + 2.0f, r.y + 16.0f, uw + 1.0f, 12.0f}, 0, 0);
        }
        float mainW = rx - 6.0f - mainX;
        if (mainW < 1.0f) mainW = 1.0f;
        char *badgeUpper = NULL;
        size_t badgeLen = 0;
        ascii_upper(&row->badge, &badgeUpper, &badgeLen);
        float bw = badgeLen > 0 ? wf_measure_text(badgeUpper, 8.5f, 3) + 12.0f : 0.0f;
        float nameMax = mainW - (bw > 0.0f ? bw + 6.0f : 0.0f);
        if (nameMax < 1.0f) nameMax = 1.0f;
        float measuredName = measure_wfstr(&row->ssid, 12.5f, 2);
        float actualNameW = measuredName < nameMax ? measuredName : nameMax;
        draw_text_box(rt, &row->ssid, 12.5f, 2, t->ink, (WfRect){mainX, r.y + 6.0f, nameMax, 16.0f}, 0, 1);
        if (bw > 0.0f) {
            WfRect br = {mainX + actualNameW + 6.0f, r.y + 7.0f, bw, 13.0f};
            int isBest = row->badge.len == 4 && row->badge.data && memcmp(row->badge.data, "Best", 4) == 0;
            if (isBest) {
                fill_rr(rt, br, 6.5f, t->accent);
            } else {
                fill_stroke_rr(rt, br, 6.5f, t->card_strong, t->hairline, 1.0f);
            }
            WfStr bs = {badgeUpper, badgeLen};
            draw_text_box(rt, &bs, 8.5f, 3, isBest ? t->accent_ink : t->muted,
                          (WfRect){br.x + 6.0f, br.y + 2.0f, bw - 12.0f, 10.0f}, 1, 1);
        }
        free(badgeUpper);
        draw_text_box(rt, &row->sub, 10.5f, 1, t->muted,
                      (WfRect){mainX, r.y + 24.0f, mainW, 14.0f}, 0, 1);
    }
}

static void draw_live(ID2D1RenderTarget *rt, const WfModel *m, const WfLayout *l,
                      const WfTheme *t, const WfInteraction *in) {
    WfColor spark = m->mood_weak ? t->warm : t->accent;

    // Hero
    WfRect hero = l->hero;
    WfColor heroTop = t->dark ? wf_rgba(255, 255, 255, 0.105f) : wf_rgba(255, 255, 255, 0.74f);
    WfColor heroBot = t->dark ? wf_rgba(255, 255, 255, 0.035f) : wf_rgba(255, 255, 255, 0.36f);
    if (t->high_contrast) {
        fill_stroke_rr(rt, hero, 24.0f, t->card, t->card_border, 1.5f);
    } else {
        fill_gradient_rr(rt, hero, 24.0f, heroTop, heroBot);
        stroke_rr(rt, hero, 24.0f, t->card_border, 1.0f);
    }

    WfRect orb = {hero.x + 12.0f, hero.y + 12.5f, 48.0f, 48.0f};
    float ocx = orb.x + 24.0f, ocy = orb.y + 24.0f;
    fill_gradient_circle(rt, ocx, ocy, 24.0f, t->orb_a, t->orb_b);
    draw_wifi(rt, ocx, ocy, 25.0f, t->orb_fg);
    float dotCx = orb.x + orb.w - 6.0f;
    float dotCy = orb.y + orb.h - 7.0f;
    fill_circle(rt, dotCx, dotCy, 6.5f, t->dot_ring);
    fill_circle(rt, dotCx, dotCy, 4.0f, spark);

    float mainX = hero.x + 71.0f;
    float rightW = 84.0f;
    float mainW = hero.x + hero.w - 13.0f - rightW - 8.0f - mainX;
    draw_literal(rt, "CURRENT NETWORK", 9.5f, 3, t->faint,
                 (WfRect){mainX, hero.y + 11.5f, mainW, 12.0f}, 0, 1);
    draw_text_box(rt, &m->ssid, 17.0f, 2, t->ink, (WfRect){mainX, hero.y + 23.0f, mainW, 21.0f}, 0, 1);
    draw_text_box(rt, &m->meta, 11.0f, 1, t->muted, (WfRect){mainX, hero.y + 46.0f, mainW, 14.0f}, 0, 1);

    float rw = measure_wfstr(&m->rssi, 27.0f, 2);
    float uw = measure_wfstr(&m->rssi_unit, 10.0f, 2);
    float gap = uw > 0.0f ? 3.0f : 0.0f;
    float totalW = rw + gap + uw;
    float rightEdge = hero.x + hero.w - 13.0f;
    draw_text_box(rt, &m->rssi, 27.0f, 2, t->ink,
                  (WfRect){rightEdge - totalW, hero.y + 9.0f, rw + 2.0f, 33.0f}, 0, 0);
    if (uw > 0.0f) {
        draw_text_box(rt, &m->rssi_unit, 10.0f, 2, t->muted,
                      (WfRect){rightEdge - uw, hero.y + 22.0f, uw + 1.0f, 13.0f}, 0, 0);
    }
    draw_sparkline(rt, (WfRect){rightEdge - 84.0f, hero.y + 43.0f, 84.0f, 22.0f}, m, spark);

    draw_tile(rt, l->scan, WF_CTRL_SCAN, 0, "Scan now", "Refresh nearby", m, t, in);
    draw_tile(rt, l->reconnect, WF_CTRL_RECONNECT, 1, "Reconnect", "Join strongest", m, t, in);
    draw_auto_card(rt, m, l, t, in, 0);

    WfRect section = l->section;
    int truncated = m->row_count > 0 && l->visible_rows < m->row_count;
    int show_section = l->show_list || truncated;
    if (show_section) {
        draw_literal(rt, "SAVED NEARBY", 9.5f, 3, t->faint,
                     (WfRect){section.x + 4.0f, section.y + 2.5f, 140.0f, 13.0f}, 0, 0);
    }
    char summary[64];
    WfStr summary_str = {summary, 0};
    const WfStr *chip_str = &m->nearby_chip;
    if (show_section && truncated) {
        snprintf(summary, sizeof(summary), "Showing %zu of %zu", l->visible_rows, m->row_count);
        summary_str.len = strlen(summary);
        chip_str = &summary_str;
    }
#ifdef WF_UI_TEST
    if (show_section && truncated) {
        snprintf(g_list_note, sizeof(g_list_note), "%s", summary);
    } else {
        g_list_note[0] = 0;
    }
#endif
    if (show_section && chip_str->len > 0) {
        float tw = measure_wfstr(chip_str, 10.0f, 2);
        float cw = tw + 16.0f;
        if (cw > 190.0f) cw = 190.0f;
        WfRect chip = {section.x + section.w - cw, section.y, cw, 18.0f};
        fill_stroke_rr(rt, chip, 9.0f, t->card, t->card_border, 1.0f);
        draw_text_box(rt, chip_str, 10.0f, 2, t->muted,
                      (WfRect){chip.x + 8.0f, chip.y + 2.5f, cw - 16.0f, 13.0f}, 1, 1);
    }
    draw_net_list(rt, m, l, t);
}

static void draw_permission(ID2D1RenderTarget *rt, const WfModel *m, const WfLayout *l,
                            const WfTheme *t, const WfInteraction *in) {
    WfRect card = l->perm_card;
    fill_stroke_rr(rt, card, 24.0f, t->card, t->card_border, 1.0f);
    float cx = card.x + card.w * 0.5f;
    WfRect orb = {cx - 26.0f, card.y + 18.0f, 52.0f, 52.0f};
    if (t->high_contrast) {
        fill_gradient_circle(rt, cx, orb.y + 26.0f, 26.0f, t->orb_a, t->orb_b);
    } else {
        fill_gradient_circle(rt, cx, orb.y + 26.0f, 26.0f, wf_rgba(109, 87, 64, 1.0f),
                             wf_rgba(43, 34, 24, 1.0f));
    }
    draw_location_arrow(rt, cx, orb.y + 26.0f, 23.0f,
                        t->high_contrast ? t->orb_fg : wf_rgba(255, 230, 196, 1.0f));
    float y = orb.y + 52.0f + 5.0f;
    draw_literal(rt, "PERMISSION NEEDED", 9.5f, 3, t->warm,
                 (WfRect){card.x + 16.0f, y, 292.0f, 12.0f}, 1, 0);
    y += 14.0f;
    draw_text_box(rt, &m->permission_title, 16.0f, 2, t->ink,
                  (WfRect){card.x + 16.0f, y, 292.0f, 21.0f}, 1, 1);
    y += 24.0f;
    float bodyH = l->perm_body_h;
    if (bodyH < 18.0f) bodyH = 18.0f;
    draw_paragraph(rt, &m->permission_body, 11.5f, 1, t->muted,
                   (WfRect){cx - 134.0f, y, 268.0f, bodyH});
    y += bodyH + 9.0f;
    (void)y;
    if (!rect_empty(l->location)) {
        WfRect br = l->location;
        int hover = in->hover == WF_CTRL_LOCATION || in->pressed == WF_CTRL_LOCATION;
        if (t->high_contrast) {
            fill_stroke_rr(rt, br, 20.0f, t->accent, t->card_border, 1.5f);
        } else {
            fill_gradient_rr(rt, br, 20.0f,
                             hover ? wf_rgba(56, 115, 107, 1.0f) : t->orb_a,
                             hover ? wf_rgba(22, 52, 48, 1.0f) : t->orb_b);
        }
        float tw = measure_wfstr(&m->permission_button, 12.5f, 2);
        float totalW = tw + 6.0f + 12.0f;
        float sx = cx - totalW * 0.5f;
        float midY = br.y + br.h * 0.5f;
        draw_text_box(rt, &m->permission_button, 12.5f, 2, t->orb_fg,
                      (WfRect){sx, midY - 8.0f, tw + 1.0f, 16.0f}, 0, 0);
        draw_arrow_right(rt, sx + tw + 12.0f, midY, 12.0f, t->orb_fg);
    }
    draw_auto_card(rt, m, l, t, in, 1);
}

static void draw_notice(ID2D1RenderTarget *rt, const WfModel *m, const WfLayout *l,
                        const WfTheme *t) {
    if (m->notice.len == 0 || rect_empty(l->notice)) return;
    WfColor bg, fg;
    if (t->high_contrast) {
        bg = t->accent;
        fg = t->accent_ink;
    } else if (t->dark) {
        bg = wf_rgba(240, 250, 248, 0.94f);
        fg = wf_rgba(13, 28, 26, 1.0f);
    } else {
        bg = wf_rgba(17, 34, 32, 0.88f);
        fg = wf_rgba(244, 255, 252, 1.0f);
    }
    WfRect r = l->notice;
    fill_rr(rt, r, 14.0f, bg);
    draw_text_box(rt, &m->notice, 11.0f, 2, fg,
                  (WfRect){r.x + 13.0f, r.y + 7.0f, r.w - 26.0f, 14.0f}, 1, 1);
}

static void draw_footer(ID2D1RenderTarget *rt, const WfModel *m, const WfLayout *l,
                        const WfTheme *t, const WfInteraction *in) {
    WfRect login = l->login;
    int loginHover = in->hover == WF_CTRL_LOGIN || in->pressed == WF_CTRL_LOGIN;
    fill_stroke_rr(rt, login, login.h * 0.5f, loginHover ? t->card_strong : t->card,
                   t->card_border, 1.0f);
    WfRect orb = {login.x + 4.0f, login.y + 4.0f, 26.0f, 26.0f};
    fill_stroke_circle(rt, orb.x + 13.0f, orb.y + 13.0f, 13.0f, t->card_strong, t->card_border, 1.0f);
    draw_power(rt, orb.x + 13.0f, orb.y + 13.0f, 13.0f, t->accent);
    draw_literal(rt, "Start at login", 11.5f, 2, t->ink,
                 (WfRect){login.x + 37.0f, login.y + 10.0f, login.w - 37.0f - 7.0f - 28.0f - 5.0f, 15.0f},
                 0, 0);
    draw_toggle(rt, login.x + login.w - 7.0f - 28.0f, login.y + (login.h - 17.0f) * 0.5f,
                28.0f, 17.0f, m->login_on, t);

    WfRect logs = l->logs;
    int logsHover = in->hover == WF_CTRL_LOGS || in->pressed == WF_CTRL_LOGS;
    fill_stroke_rr(rt, logs, 17.0f, logsHover ? t->card_strong : t->card, t->card_border, 1.0f);
    draw_doc(rt, logs.x + 17.0f, logs.y + 17.0f, 15.0f, t->ink);

    WfRect quit = l->quit;
    int quitHover = in->hover == WF_CTRL_QUIT || in->pressed == WF_CTRL_QUIT;
    fill_stroke_rr(rt, quit, 17.0f, quitHover ? t->card_strong : t->card, t->card_border, 1.0f);
    draw_literal(rt, "Quit", 12.0f, 2, t->ink, (WfRect){quit.x, quit.y + 9.0f, quit.w, 16.0f}, 1, 0);
}

static void draw_focus_ring(ID2D1RenderTarget *rt, const WfLayout *l, const WfTheme *t,
                            const WfInteraction *in) {
    if (in->focused == WF_CTRL_NONE) return;
    WfRect r = {0, 0, 0, 0};
    float radius = 17.0f;
    switch (in->focused) {
        case WF_CTRL_SCAN:
        case WF_CTRL_RECONNECT:
            r = in->focused == WF_CTRL_SCAN ? l->scan : l->reconnect;
            radius = 26.0f;
            break;
        case WF_CTRL_AUTO:
            r = l->auto_card;
            radius = 22.0f;
            break;
        case WF_CTRL_LOGIN:
            r = l->login;
            radius = r.h * 0.5f;
            break;
        case WF_CTRL_LOGS:
            r = l->logs;
            radius = 17.0f;
            break;
        case WF_CTRL_QUIT:
            r = l->quit;
            radius = 17.0f;
            break;
        case WF_CTRL_LOCATION:
            r = l->location;
            radius = 20.0f;
            break;
        default:
            return;
    }
    if (rect_empty(r)) return;
    WfColor ring = t->accent;
    stroke_rr(rt, r, radius, ring, 2.5f);
    if (!t->high_contrast) {
        /* A thin contrasting inner line keeps the ring visible on accent fills. */
        stroke_rr(rt, rect_inset(r, 2.0f), radius > 2.0f ? radius - 2.0f : 0.0f, t->bg, 1.0f);
    }
}

/* ---- Public surface API ---------------------------------------------- */

WfSurface *wf_surface_create(int pixel_w, int pixel_h, float dpi) {
    if (pixel_w <= 0 || pixel_h <= 0 || pixel_w > 8192 || pixel_h > 8192 || dpi <= 0.0f) return NULL;
    if (!wf_render_init()) return NULL;
    WfSurface *s = (WfSurface *)calloc(1, sizeof(WfSurface));
    if (!s) return NULL;
    s->w = pixel_w;
    s->h = pixel_h;
    s->dpi = dpi;
    if (FAILED(g_wic->lpVtbl->CreateBitmap(g_wic, (UINT)pixel_w, (UINT)pixel_h,
                                           &WF_GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad,
                                           &s->bitmap))) {
        wf_surface_destroy(s);
        return NULL;
    }
    D2D1_RENDER_TARGET_PROPERTIES props;
    memset(&props, 0, sizeof(props));
    props.type = D2D1_RENDER_TARGET_TYPE_DEFAULT;
    props.pixelFormat.format = WF_DXGI_FORMAT_B8G8R8A8_UNORM;
    props.pixelFormat.alphaMode = D2D1_ALPHA_MODE_PREMULTIPLIED;
    props.dpiX = dpi;
    props.dpiY = dpi;
    props.usage = D2D1_RENDER_TARGET_USAGE_NONE;
    props.minLevel = D2D1_FEATURE_LEVEL_DEFAULT;
    if (FAILED(g_d2d->lpVtbl->CreateWicBitmapRenderTarget(g_d2d, s->bitmap, &props, &s->rt))) {
        wf_surface_destroy(s);
        return NULL;
    }
    s->pixels = (uint32_t *)malloc((size_t)pixel_w * (size_t)pixel_h * 4u);
    if (!s->pixels) {
        wf_surface_destroy(s);
        return NULL;
    }
    return s;
}

void wf_surface_destroy(WfSurface *s) {
    if (!s) return;
    if (s->rt) s->rt->lpVtbl->Release(s->rt);
    if (s->bitmap) s->bitmap->lpVtbl->Release(s->bitmap);
    free(s->pixels);
    free(s);
}

static int surface_sync_pixels(WfSurface *s) {
    WICRect rect = {0, 0, s->w, s->h};
    IWICBitmapLock *lock = NULL;
    if (FAILED(s->bitmap->lpVtbl->Lock(s->bitmap, &rect, WICBitmapLockRead, &lock))) return 0;
    UINT stride = 0, size = 0;
    BYTE *data = NULL;
    if (FAILED(lock->lpVtbl->GetStride(lock, &stride)) ||
        FAILED(lock->lpVtbl->GetDataPointer(lock, &size, &data))) {
        lock->lpVtbl->Release(lock);
        return 0;
    }
    size_t row = (size_t)s->w * 4u;
    if (stride == row) {
        memcpy(s->pixels, data, (size_t)s->h * row);
    } else {
        for (int y = 0; y < s->h; y++) {
            memcpy((BYTE *)s->pixels + (size_t)y * row, data + (size_t)y * stride, row);
        }
    }
    lock->lpVtbl->Release(lock);
    return 1;
}

int wf_surface_render_popover(WfSurface *s, const WfModel *m, const WfLayout *l,
                              const WfTheme *t, const WfInteraction *in,
                              int with_backdrop) {
    if (!s || !m || !l || !t || !in) return 0;
    ID2D1RenderTarget *rt = s->rt;
    rt->lpVtbl->BeginDraw(rt);
    rt->lpVtbl->SetTransform(rt, &(D2D1_MATRIX_3X2_F){1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f});
    rt->lpVtbl->SetTextAntialiasMode(rt, D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    if (with_backdrop) {
        D2D1_COLOR_F bd = d2c(t->backdrop);
        rt->lpVtbl->Clear(rt, &bd);
    } else {
        D2D1_COLOR_F clear = {0, 0, 0, 0};
        rt->lpVtbl->Clear(rt, &clear);
    }

    WfRect body = {WF_SHADOW_PAD, WF_SHADOW_PAD, l->body_w, l->body_h};
    if (!t->high_contrast) {
        int layers = 12;
        for (int i = layers; i >= 1; i--) {
            float d = (float)i * 1.25f;
            WfRect sr = {body.x - d, body.y - d + 3.0f, body.w + 2.0f * d, body.h + 2.0f * d};
            fill_rr(rt, sr, 28.0f + d, with_alpha(t->shadow, 1.0f));
        }
    }
    fill_rr(rt, body, 28.0f, t->bg);
    stroke_rr(rt, body, 28.0f, t->card_border, t->high_contrast ? 2.0f : 1.0f);

    draw_topline(rt, m, l, t);
    if (m->mode_live) {
        draw_live(rt, m, l, t, in);
    } else {
        draw_permission(rt, m, l, t, in);
    }
    draw_notice(rt, m, l, t);
    draw_footer(rt, m, l, t, in);
    draw_focus_ring(rt, l, t, in);

    HRESULT hr = rt->lpVtbl->EndDraw(rt, NULL, NULL);
    if (FAILED(hr)) return 0;
    return surface_sync_pixels(s);
}

int wf_surface_render_icon(WfSurface *s, int signal_bars, int tone, const WfTheme *t,
                           const WfColor *background) {
    if (!s || !t) return 0;
    if (signal_bars < 0) signal_bars = 0;
    if (signal_bars > 4) signal_bars = 4;
    ID2D1RenderTarget *rt = s->rt;
    rt->lpVtbl->BeginDraw(rt);
    rt->lpVtbl->SetTransform(rt, &(D2D1_MATRIX_3X2_F){1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f});
    if (background) {
        D2D1_COLOR_F bg = d2c(*background);
        rt->lpVtbl->Clear(rt, &bg);
    } else {
        D2D1_COLOR_F clear = {0, 0, 0, 0};
        rt->lpVtbl->Clear(rt, &clear);
    }
    float size = (float)(s->w < s->h ? s->w : s->h);
    WfColor active = tone == 1 ? t->warm : (tone == 2 ? t->muted : t->accent);
    WfColor off = with_alpha(active, 0.28f);
    float heights[4] = {0.27f, 0.45f, 0.63f, 0.81f};
    float barW = size * 0.135f;
    float gap = size * 0.095f;
    float totalW = 4.0f * barW + 3.0f * gap;
    float startX = (size - totalW) * 0.5f;
    float baseY = size * 0.86f;
    for (int i = 0; i < 4; i++) {
        float h = heights[i] * size;
        WfRect r = {startX + (float)i * (barW + gap), baseY - h, barW, h};
        fill_rr(rt, r, barW * 0.5f, i < signal_bars ? active : off);
    }
    HRESULT hr = rt->lpVtbl->EndDraw(rt, NULL, NULL);
    if (FAILED(hr)) return 0;
    return surface_sync_pixels(s);
}

const uint32_t *wf_surface_pixels(const WfSurface *s, int *w, int *h) {
    if (!s) return NULL;
    if (w) *w = s->w;
    if (h) *h = s->h;
    return s->pixels;
}

int wf_surface_save_png(const WfSurface *s, const char *path_utf8) {
    if (!s || !path_utf8 || !s->pixels || !s->bitmap) return 0;
    if (!g_wic) return 0;
    size_t units = 0;
    uint16_t *wpath = wf_utf8_to_utf16(path_utf8, strlen(path_utf8), &units);
    if (!wpath) return 0;
    IWICStream *stream = NULL;
    IWICBitmapEncoder *encoder = NULL;
    IWICBitmapFrameEncode *frame = NULL;
    int ok = 0;
    if (FAILED(g_wic->lpVtbl->CreateStream(g_wic, &stream))) goto done;
    if (FAILED(stream->lpVtbl->InitializeFromFilename(stream, (const WCHAR *)wpath, GENERIC_WRITE)))
        goto done;
    if (FAILED(g_wic->lpVtbl->CreateEncoder(g_wic, &WF_GUID_ContainerFormatPng, NULL, &encoder)))
        goto done;
    if (FAILED(encoder->lpVtbl->Initialize(encoder, (void *)stream, WICBitmapEncoderNoCache)))
        goto done;
    if (FAILED(encoder->lpVtbl->CreateNewFrame(encoder, &frame, NULL))) goto done;
    if (FAILED(frame->lpVtbl->Initialize(frame, NULL))) goto done;
    if (FAILED(frame->lpVtbl->SetSize(frame, (UINT)s->w, (UINT)s->h))) goto done;
    WICPixelFormatGUID fmt = WF_GUID_WICPixelFormat32bppBGRA;
    if (FAILED(frame->lpVtbl->SetPixelFormat(frame, &fmt))) goto done;
    if (IsEqualGUID(&fmt, &WF_GUID_WICPixelFormat32bppBGRA)) {
        size_t count = (size_t)s->w * (size_t)s->h;
        BYTE *buf = (BYTE *)malloc(count * 4u);
        if (!buf) goto done;
        const uint32_t *src = s->pixels;
        for (size_t i = 0; i < count; i++) {
            uint32_t p = src[i];
            unsigned a = (p >> 24) & 0xFFu;
            unsigned r = (p >> 16) & 0xFFu;
            unsigned g = (p >> 8) & 0xFFu;
            unsigned b = p & 0xFFu;
            if (a != 0u && a != 255u) {
                r = (r * 255u + a / 2u) / a;
                g = (g * 255u + a / 2u) / a;
                b = (b * 255u + a / 2u) / a;
                if (r > 255u) r = 255u;
                if (g > 255u) g = 255u;
                if (b > 255u) b = 255u;
            }
            buf[i * 4 + 0] = (BYTE)b;
            buf[i * 4 + 1] = (BYTE)g;
            buf[i * 4 + 2] = (BYTE)r;
            buf[i * 4 + 3] = (BYTE)a;
        }
        HRESULT wr = frame->lpVtbl->WritePixels(frame, (UINT)s->h, (UINT)(s->w * 4),
                                                (UINT)(count * 4u), buf);
        free(buf);
        if (FAILED(wr)) goto done;
    } else if (IsEqualGUID(&fmt, &WF_GUID_WICPixelFormat24bppBGR)) {
        size_t count = (size_t)s->w * (size_t)s->h;
        BYTE *buf = (BYTE *)malloc(count * 3u);
        if (!buf) goto done;
        const uint32_t *src = s->pixels;
        for (size_t i = 0; i < count; i++) {
            uint32_t p = src[i];
            buf[i * 3 + 0] = (BYTE)(p & 0xFFu);
            buf[i * 3 + 1] = (BYTE)((p >> 8) & 0xFFu);
            buf[i * 3 + 2] = (BYTE)((p >> 16) & 0xFFu);
        }
        HRESULT wr = frame->lpVtbl->WritePixels(frame, (UINT)s->h, (UINT)(s->w * 3),
                                                (UINT)(count * 3u), buf);
        free(buf);
        if (FAILED(wr)) goto done;
    } else {
        goto done;
    }
    if (FAILED(frame->lpVtbl->Commit(frame))) goto done;
    if (FAILED(encoder->lpVtbl->Commit(encoder))) goto done;
    ok = 1;

done:
    if (frame) frame->lpVtbl->Release(frame);
    if (encoder) encoder->lpVtbl->Release(encoder);
    if (stream) stream->lpVtbl->Release(stream);
    free(wpath);
    return ok;
}
