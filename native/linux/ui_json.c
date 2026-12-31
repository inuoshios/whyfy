/* Strict, bounded JSON parser for the popover UiModel.
 *
 * Accepts only UTF-8 JSON objects, ignores unknown fields, tolerates missing
 * or mistyped fields by leaving their defaults, and rejects malformed input
 * as a whole so a bad update never replaces a good model.
 */
#include "ui_internal.h"

#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static char *dup_str(const char *s) {
    return g_strdup(s != NULL ? s : "");
}

void wf_model_init(WfUiModel *m) {
    memset(m, 0, sizeof(*m));
    m->mode = dup_str("");
    m->menu_title = dup_str("");
    m->chip = dup_str("");
    m->chip_tone = dup_str("");
    m->ssid = dup_str("");
    m->meta = dup_str("");
    m->rssi = dup_str("");
    m->rssi_unit = dup_str("");
    m->mood = dup_str("");
    m->auto_caption = dup_str("");
    m->nearby_chip = dup_str("");
    m->permission_title = dup_str("");
    m->permission_body = dup_str("");
    m->permission_button = dup_str("");
    m->notice = dup_str("");
    m->rows = g_ptr_array_new();
    m->spark = g_array_new(FALSE, FALSE, sizeof(int64_t));
}

static void row_free(gpointer p) {
    WfUiRow *r = p;
    if (r == NULL) {
        return;
    }
    g_free(r->ssid);
    g_free(r->sub);
    g_free(r->badge);
    g_free(r->rssi);
    g_free(r->rssi_unit);
    g_free(r->tone);
    g_free(r);
}

void wf_model_clear(WfUiModel *m) {
    if (m == NULL) {
        return;
    }
    g_free(m->mode);
    g_free(m->menu_title);
    g_free(m->chip);
    g_free(m->chip_tone);
    g_free(m->ssid);
    g_free(m->meta);
    g_free(m->rssi);
    g_free(m->rssi_unit);
    g_free(m->mood);
    g_free(m->auto_caption);
    g_free(m->nearby_chip);
    g_free(m->permission_title);
    g_free(m->permission_body);
    g_free(m->permission_button);
    g_free(m->notice);
    if (m->rows != NULL) {
        g_ptr_array_set_free_func(m->rows, row_free);
        g_ptr_array_free(m->rows, TRUE);
    }
    if (m->spark != NULL) {
        g_array_free(m->spark, TRUE);
    }
    memset(m, 0, sizeof(*m));
}

static WfUiRow *row_new(void) {
    WfUiRow *r = g_new0(WfUiRow, 1);
    r->ssid = dup_str("");
    r->sub = dup_str("");
    r->badge = dup_str("");
    r->rssi = dup_str("");
    r->rssi_unit = dup_str("");
    r->tone = dup_str("");
    return r;
}

typedef struct {
    const char *p;
    const char *end;
    int depth;
} Parser;

#define WF_JSON_MAX_DEPTH 64

static void skip_ws(Parser *ps) {
    while (ps->p < ps->end) {
        unsigned char c = (unsigned char)*ps->p;
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            ps->p++;
        } else {
            break;
        }
    }
}

static gboolean parse_value(Parser *ps);

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static gboolean parse_hex4(Parser *ps, unsigned *out) {
    if (ps->end - ps->p < 4) {
        return FALSE;
    }
    unsigned v = 0;
    for (int i = 0; i < 4; i++) {
        int h = hex_val(ps->p[i]);
        if (h < 0) {
            return FALSE;
        }
        v = (v << 4) | (unsigned)h;
    }
    ps->p += 4;
    *out = v;
    return TRUE;
}

static void append_utf8(GString *s, unsigned cp) {
    char buf[4];
    int n = 0;
    if (cp <= 0x7F) {
        buf[0] = (char)cp;
        n = 1;
    } else if (cp <= 0x7FF) {
        buf[0] = (char)(0xC0 | (cp >> 6));
        buf[1] = (char)(0x80 | (cp & 0x3F));
        n = 2;
    } else if (cp <= 0xFFFF) {
        buf[0] = (char)(0xE0 | (cp >> 12));
        buf[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        buf[2] = (char)(0x80 | (cp & 0x3F));
        n = 3;
    } else {
        buf[0] = (char)(0xF0 | (cp >> 18));
        buf[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        buf[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        buf[3] = (char)(0x80 | (cp & 0x3F));
        n = 4;
    }
    g_string_append_len(s, buf, n);
}

/* Append one decoded character, replacing controls so Pango keeps one line. */
static void append_clean(GString *s, unsigned cp) {
    if (cp == 0) {
        cp = 0xFFFD;
    } else if (cp < 0x20 || cp == 0x7F) {
        cp = ' ';
    }
    append_utf8(s, cp);
}

/* Parses a JSON string into a newly allocated sanitized UTF-8 string. */
static gboolean parse_string(Parser *ps, char **out) {
    if (ps->p >= ps->end || *ps->p != '"') {
        return FALSE;
    }
    ps->p++;
    GString *s = g_string_new(NULL);
    while (ps->p < ps->end) {
        if (s->len > WF_UI_MAX_STRING_BYTES) {
            g_string_free(s, TRUE);
            return FALSE;
        }
        unsigned char c = (unsigned char)*ps->p;
        if (c == '"') {
            ps->p++;
            if (!g_utf8_validate(s->str, (gssize)s->len, NULL)) {
                g_string_free(s, TRUE);
                return FALSE;
            }
            if (out != NULL) {
                *out = g_string_free(s, FALSE);
            } else {
                g_string_free(s, TRUE);
            }
            return TRUE;
        }
        if (c < 0x20) {
            g_string_free(s, TRUE);
            return FALSE;
        }
        if (c == '\\') {
            ps->p++;
            if (ps->p >= ps->end) {
                g_string_free(s, TRUE);
                return FALSE;
            }
            char e = *ps->p++;
            switch (e) {
                case '"': g_string_append_c(s, '"'); break;
                case '\\': g_string_append_c(s, '\\'); break;
                case '/': g_string_append_c(s, '/'); break;
                case 'b': g_string_append_c(s, '\b'); break;
                case 'f': g_string_append_c(s, '\f'); break;
                case 'n': g_string_append_c(s, '\n'); break;
                case 'r': g_string_append_c(s, '\r'); break;
                case 't': g_string_append_c(s, '\t'); break;
                case 'u': {
                    unsigned cp = 0;
                    if (!parse_hex4(ps, &cp)) {
                        g_string_free(s, TRUE);
                        return FALSE;
                    }
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        if (ps->end - ps->p < 2 || ps->p[0] != '\\' || ps->p[1] != 'u') {
                            g_string_free(s, TRUE);
                            return FALSE;
                        }
                        ps->p += 2;
                        unsigned low = 0;
                        if (!parse_hex4(ps, &low) || low < 0xDC00 || low > 0xDFFF) {
                            g_string_free(s, TRUE);
                            return FALSE;
                        }
                        cp = 0x10000u + ((cp - 0xD800u) << 10) + (low - 0xDC00u);
                    } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                        g_string_free(s, TRUE);
                        return FALSE;
                    }
                    append_clean(s, cp);
                    break;
                }
                default:
                    g_string_free(s, TRUE);
                    return FALSE;
            }
            continue;
        }
        /* Copy one valid UTF-8 sequence (validated globally before parsing). */
        int n = 1;
        if (c >= 0xF0) n = 4;
        else if (c >= 0xE0) n = 3;
        else if (c >= 0xC0) n = 2;
        if (ps->p + n > ps->end) {
            g_string_free(s, TRUE);
            return FALSE;
        }
        unsigned cp = 0;
        if (n == 1) {
            cp = c;
        } else if (n == 2) {
            cp = ((unsigned)(c & 0x1F) << 6) | ((unsigned char)ps->p[1] & 0x3F);
        } else if (n == 3) {
            cp = ((unsigned)(c & 0x0F) << 12) | (((unsigned char)ps->p[1] & 0x3F) << 6) |
                 ((unsigned char)ps->p[2] & 0x3F);
        } else {
            cp = ((unsigned)(c & 0x07) << 18) | (((unsigned char)ps->p[1] & 0x3F) << 12) |
                 (((unsigned char)ps->p[2] & 0x3F) << 6) |
                 ((unsigned char)ps->p[3] & 0x3F);
        }
        /* Raw control characters were checked above; NUL bytes are not valid
         * JSON text inside a string and g_utf8_validate rejects them. */
        append_clean(s, cp);
        ps->p += n;
    }
    g_string_free(s, TRUE);
    return FALSE;
}

/* Parses a JSON number, validating the full grammar. Reports whether the
 * value is an exact int64 and returns it. */
static gboolean parse_number(Parser *ps, gboolean *is_int, int64_t *ival) {
    const char *start = ps->p;
    if (ps->p >= ps->end) {
        return FALSE;
    }
    gboolean neg = FALSE;
    if (*ps->p == '-') {
        neg = TRUE;
        ps->p++;
    }
    if (ps->p >= ps->end) {
        return FALSE;
    }
    if (*ps->p == '0') {
        ps->p++;
        if (ps->p < ps->end && *ps->p >= '0' && *ps->p <= '9') {
            return FALSE;
        }
    } else if (*ps->p >= '1' && *ps->p <= '9') {
        while (ps->p < ps->end && *ps->p >= '0' && *ps->p <= '9') {
            ps->p++;
        }
    } else {
        return FALSE;
    }
    gboolean integral = TRUE;
    if (ps->p < ps->end && *ps->p == '.') {
        integral = FALSE;
        ps->p++;
        if (ps->p >= ps->end || *ps->p < '0' || *ps->p > '9') {
            return FALSE;
        }
        while (ps->p < ps->end && *ps->p >= '0' && *ps->p <= '9') {
            ps->p++;
        }
    }
    if (ps->p < ps->end && (*ps->p == 'e' || *ps->p == 'E')) {
        integral = FALSE;
        ps->p++;
        if (ps->p < ps->end && (*ps->p == '+' || *ps->p == '-')) {
            ps->p++;
        }
        if (ps->p >= ps->end || *ps->p < '0' || *ps->p > '9') {
            return FALSE;
        }
        while (ps->p < ps->end && *ps->p >= '0' && *ps->p <= '9') {
            ps->p++;
        }
    }
    const char *end = ps->p;
    *is_int = FALSE;
    *ival = 0;
    if (integral) {
        /* Manual accumulation avoids depending on a NUL-terminated slice. */
        int64_t v = 0;
        gboolean overflow = FALSE;
        const char *q = start + (neg ? 1 : 0);
        uint64_t limit = neg ? (uint64_t)INT64_MAX + 1u : (uint64_t)INT64_MAX;
        uint64_t uv = 0;
        while (q < end) {
            unsigned d = (unsigned)(*q - '0');
            if (uv > (limit - d) / 10u) {
                overflow = TRUE;
                break;
            }
            uv = uv * 10u + d;
            q++;
        }
        if (!overflow) {
            if (neg) {
                if (uv == (uint64_t)INT64_MAX + 1u) {
                    v = INT64_MIN;
                } else {
                    v = -(int64_t)uv;
                }
            } else {
                v = (int64_t)uv;
            }
            *is_int = TRUE;
            *ival = v;
        }
    } else {
        /* Accept exponent/decimal numbers only if they fit an integral int64. */
        size_t n = (size_t)(end - start);
        if (n < 64) {
            char buf[64];
            memcpy(buf, start, n);
            buf[n] = '\0';
            char *ep = NULL;
            double d = strtod(buf, &ep);
            if (ep == buf + n && isfinite(d) && d >= -9.0e18 && d <= 9.0e18 &&
                d == (double)(int64_t)d) {
                *is_int = TRUE;
                *ival = (int64_t)d;
            }
        }
    }
    return TRUE;
}

static gboolean parse_literal(Parser *ps, const char *lit) {
    size_t n = strlen(lit);
    if ((size_t)(ps->end - ps->p) < n || memcmp(ps->p, lit, n) != 0) {
        return FALSE;
    }
    ps->p += n;
    return TRUE;
}

static gboolean parse_array_skip(Parser *ps) {
    if (*ps->p != '[') return FALSE;
    ps->p++;
    skip_ws(ps);
    if (ps->p < ps->end && *ps->p == ']') {
        ps->p++;
        return TRUE;
    }
    while (TRUE) {
        if (!parse_value(ps)) return FALSE;
        skip_ws(ps);
        if (ps->p >= ps->end) return FALSE;
        if (*ps->p == ',') {
            ps->p++;
            skip_ws(ps);
            continue;
        }
        if (*ps->p == ']') {
            ps->p++;
            return TRUE;
        }
        return FALSE;
    }
}

static gboolean parse_object_skip(Parser *ps) {
    if (*ps->p != '{') return FALSE;
    ps->p++;
    skip_ws(ps);
    if (ps->p < ps->end && *ps->p == '}') {
        ps->p++;
        return TRUE;
    }
    while (TRUE) {
        if (!parse_string(ps, NULL)) return FALSE;
        skip_ws(ps);
        if (ps->p >= ps->end || *ps->p != ':') return FALSE;
        ps->p++;
        skip_ws(ps);
        if (!parse_value(ps)) return FALSE;
        skip_ws(ps);
        if (ps->p >= ps->end) return FALSE;
        if (*ps->p == ',') {
            ps->p++;
            skip_ws(ps);
            continue;
        }
        if (*ps->p == '}') {
            ps->p++;
            return TRUE;
        }
        return FALSE;
    }
}

static gboolean parse_value(Parser *ps) {
    if (++ps->depth > WF_JSON_MAX_DEPTH) {
        ps->depth--;
        return FALSE;
    }
    skip_ws(ps);
    gboolean ok = FALSE;
    if (ps->p < ps->end) {
        char c = *ps->p;
        if (c == '"') {
            ok = parse_string(ps, NULL);
        } else if (c == '{') {
            ok = parse_object_skip(ps);
        } else if (c == '[') {
            ok = parse_array_skip(ps);
        } else if (c == 't') {
            ok = parse_literal(ps, "true");
        } else if (c == 'f') {
            ok = parse_literal(ps, "false");
        } else if (c == 'n') {
            ok = parse_literal(ps, "null");
        } else if (c == '-' || (c >= '0' && c <= '9')) {
            gboolean is_int = FALSE;
            int64_t iv = 0;
            ok = parse_number(ps, &is_int, &iv);
        }
    }
    ps->depth--;
    return ok;
}

static gboolean parse_string_field(Parser *ps, char **dst) {
    skip_ws(ps);
    if (ps->p < ps->end && *ps->p == '"') {
        char *s = NULL;
        if (!parse_string(ps, &s)) {
            return FALSE;
        }
        g_free(*dst);
        *dst = s;
        return TRUE;
    }
    return parse_value(ps);
}

static gboolean parse_bool_field(Parser *ps, gboolean *dst) {
    skip_ws(ps);
    if (ps->p < ps->end && *ps->p == 't') {
        if (!parse_literal(ps, "true")) return FALSE;
        *dst = TRUE;
        return TRUE;
    }
    if (ps->p < ps->end && *ps->p == 'f') {
        if (!parse_literal(ps, "false")) return FALSE;
        *dst = FALSE;
        return TRUE;
    }
    return parse_value(ps);
}

static gboolean parse_spark(Parser *ps, GArray *spark) {
    skip_ws(ps);
    if (ps->p >= ps->end || *ps->p != '[') {
        return parse_value(ps);
    }
    ps->p++;
    skip_ws(ps);
    if (ps->p < ps->end && *ps->p == ']') {
        ps->p++;
        return TRUE;
    }
    while (TRUE) {
        skip_ws(ps);
        if (ps->p >= ps->end) return FALSE;
        if (*ps->p == '-' || (*ps->p >= '0' && *ps->p <= '9')) {
            gboolean is_int = FALSE;
            int64_t iv = 0;
            if (!parse_number(ps, &is_int, &iv)) return FALSE;
            if (is_int && spark->len < WF_UI_MAX_SPARK) {
                g_array_append_val(spark, iv);
            }
        } else {
            if (!parse_value(ps)) return FALSE;
        }
        skip_ws(ps);
        if (ps->p >= ps->end) return FALSE;
        if (*ps->p == ',') {
            ps->p++;
            continue;
        }
        if (*ps->p == ']') {
            ps->p++;
            return TRUE;
        }
        return FALSE;
    }
}

static gboolean parse_bars(Parser *ps, int *bars) {
    skip_ws(ps);
    if (ps->p < ps->end && (*ps->p == '-' || (*ps->p >= '0' && *ps->p <= '9'))) {
        gboolean is_int = FALSE;
        int64_t iv = 0;
        if (!parse_number(ps, &is_int, &iv)) return FALSE;
        if (is_int) {
            if (iv < 0) iv = 0;
            if (iv > 4) iv = 4;
            *bars = (int)iv;
        }
        return TRUE;
    }
    /* Bare booleans/null are valid JSON values; leave bars at 0. */
    return parse_value(ps);
}

static gboolean parse_row(Parser *ps, GPtrArray *rows) {
    skip_ws(ps);
    if (ps->p >= ps->end) return FALSE;
    if (*ps->p != '{') {
        return parse_value(ps);
    }
    ps->p++;
    skip_ws(ps);
    WfUiRow *r = NULL;
    gboolean keep = rows->len < WF_UI_MAX_ROWS;
    if (keep) {
        r = row_new();
    }
    if (ps->p < ps->end && *ps->p == '}') {
        ps->p++;
        if (r != NULL) g_ptr_array_add(rows, r);
        return TRUE;
    }
    while (TRUE) {
        char *key = NULL;
        skip_ws(ps);
        if (!parse_string(ps, &key)) {
            row_free(r);
            return FALSE;
        }
        skip_ws(ps);
        if (ps->p >= ps->end || *ps->p != ':') {
            g_free(key);
            row_free(r);
            return FALSE;
        }
        ps->p++;
        gboolean ok = FALSE;
        if (r != NULL) {
            if (strcmp(key, "ssid") == 0) ok = parse_string_field(ps, &r->ssid);
            else if (strcmp(key, "sub") == 0) ok = parse_string_field(ps, &r->sub);
            else if (strcmp(key, "badge") == 0) ok = parse_string_field(ps, &r->badge);
            else if (strcmp(key, "rssi") == 0) ok = parse_string_field(ps, &r->rssi);
            else if (strcmp(key, "rssi_unit") == 0) ok = parse_string_field(ps, &r->rssi_unit);
            else if (strcmp(key, "tone") == 0) ok = parse_string_field(ps, &r->tone);
            else if (strcmp(key, "bars") == 0) ok = parse_bars(ps, &r->bars);
            else if (strcmp(key, "current") == 0) ok = parse_bool_field(ps, &r->current);
            else if (strcmp(key, "best") == 0) ok = parse_bool_field(ps, &r->best);
            else ok = parse_value(ps);
        } else {
            ok = parse_value(ps);
        }
        g_free(key);
        if (!ok) {
            row_free(r);
            return FALSE;
        }
        skip_ws(ps);
        if (ps->p >= ps->end) {
            row_free(r);
            return FALSE;
        }
        if (*ps->p == ',') {
            ps->p++;
            continue;
        }
        if (*ps->p == '}') {
            ps->p++;
            if (r != NULL) g_ptr_array_add(rows, r);
            return TRUE;
        }
        row_free(r);
        return FALSE;
    }
}

static gboolean parse_rows(Parser *ps, GPtrArray *rows) {
    skip_ws(ps);
    if (ps->p >= ps->end || *ps->p != '[') {
        return parse_value(ps);
    }
    ps->p++;
    skip_ws(ps);
    if (ps->p < ps->end && *ps->p == ']') {
        ps->p++;
        return TRUE;
    }
    while (TRUE) {
        if (!parse_row(ps, rows)) return FALSE;
        skip_ws(ps);
        if (ps->p >= ps->end) return FALSE;
        if (*ps->p == ',') {
            ps->p++;
            skip_ws(ps);
            continue;
        }
        if (*ps->p == ']') {
            ps->p++;
            return TRUE;
        }
        return FALSE;
    }
}

gboolean wf_model_parse(const uint8_t *json, size_t len, WfUiModel *out) {
    if (json == NULL || len == 0 || out == NULL) {
        return FALSE;
    }
    if (len > WF_UI_MAX_JSON_BYTES) {
        return FALSE;
    }
    if (!g_utf8_validate((const char *)json, (gssize)len, NULL)) {
        return FALSE;
    }
    /* Copy so number parsing can read short NUL-terminated slices safely. */
    char *copy = g_malloc(len + 1);
    memcpy(copy, json, len);
    copy[len] = '\0';

    Parser ps;
    ps.p = copy;
    ps.end = copy + len;
    ps.depth = 0;
    skip_ws(&ps);
    if (ps.p >= ps.end || *ps.p != '{') {
        g_free(copy);
        return FALSE;
    }
    ps.p++;
    skip_ws(&ps);

    WfUiModel m;
    wf_model_init(&m);
    gboolean ok = TRUE;

    if (ps.p < ps.end && *ps.p == '}') {
        ps.p++;
    } else {
        while (TRUE) {
            char *key = NULL;
            skip_ws(&ps);
            if (!parse_string(&ps, &key)) {
                ok = FALSE;
                break;
            }
            skip_ws(&ps);
            if (ps.p >= ps.end || *ps.p != ':') {
                g_free(key);
                ok = FALSE;
                break;
            }
            ps.p++;
            skip_ws(&ps);
            if (strcmp(key, "mode") == 0) ok = parse_string_field(&ps, &m.mode);
            else if (strcmp(key, "menu_title") == 0) ok = parse_string_field(&ps, &m.menu_title);
            else if (strcmp(key, "chip") == 0) ok = parse_string_field(&ps, &m.chip);
            else if (strcmp(key, "chip_tone") == 0) ok = parse_string_field(&ps, &m.chip_tone);
            else if (strcmp(key, "ssid") == 0) ok = parse_string_field(&ps, &m.ssid);
            else if (strcmp(key, "meta") == 0) ok = parse_string_field(&ps, &m.meta);
            else if (strcmp(key, "rssi") == 0) ok = parse_string_field(&ps, &m.rssi);
            else if (strcmp(key, "rssi_unit") == 0) ok = parse_string_field(&ps, &m.rssi_unit);
            else if (strcmp(key, "mood") == 0) ok = parse_string_field(&ps, &m.mood);
            else if (strcmp(key, "spark") == 0) ok = parse_spark(&ps, m.spark);
            else if (strcmp(key, "auto_on") == 0) ok = parse_bool_field(&ps, &m.auto_on);
            else if (strcmp(key, "auto_caption") == 0) ok = parse_string_field(&ps, &m.auto_caption);
            else if (strcmp(key, "nearby_chip") == 0) ok = parse_string_field(&ps, &m.nearby_chip);
            else if (strcmp(key, "rows") == 0) ok = parse_rows(&ps, m.rows);
            else if (strcmp(key, "login_on") == 0) ok = parse_bool_field(&ps, &m.login_on);
            else if (strcmp(key, "permission_title") == 0) ok = parse_string_field(&ps, &m.permission_title);
            else if (strcmp(key, "permission_body") == 0) ok = parse_string_field(&ps, &m.permission_body);
            else if (strcmp(key, "permission_button") == 0) ok = parse_string_field(&ps, &m.permission_button);
            else if (strcmp(key, "notice") == 0) ok = parse_string_field(&ps, &m.notice);
            else ok = parse_value(&ps);
            g_free(key);
            if (!ok) {
                break;
            }
            skip_ws(&ps);
            if (ps.p >= ps.end) {
                ok = FALSE;
                break;
            }
            if (*ps.p == ',') {
                ps.p++;
                continue;
            }
            if (*ps.p == '}') {
                ps.p++;
                break;
            }
            ok = FALSE;
            break;
        }
    }
    if (ok) {
        skip_ws(&ps);
        if (ps.p != ps.end) {
            ok = FALSE;
        }
    }
    g_free(copy);
    if (!ok) {
        wf_model_clear(&m);
        return FALSE;
    }
    *out = m;
    return TRUE;
}
