/* Strict, bounded JSON decoder for the Whyfy popover UI model. */
#include "ui_json.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* ---- UTF-8 and UTF-16 ------------------------------------------------ */

int wf_utf8_valid(const uint8_t *s, size_t len) {
    size_t i = 0;
    while (i < len) {
        uint8_t c = s[i];
        if (c < 0x80) {
            i++;
        } else if (c >= 0xC2 && c <= 0xDF) {
            if (i + 1 >= len || (s[i + 1] & 0xC0) != 0x80) return 0;
            i += 2;
        } else if (c == 0xE0) {
            if (i + 2 >= len || s[i + 1] < 0xA0 || s[i + 1] > 0xBF || (s[i + 2] & 0xC0) != 0x80) return 0;
            i += 3;
        } else if (c >= 0xE1 && c <= 0xEC) {
            if (i + 2 >= len || (s[i + 1] & 0xC0) != 0x80 || (s[i + 2] & 0xC0) != 0x80) return 0;
            i += 3;
        } else if (c == 0xED) {
            if (i + 2 >= len || s[i + 1] < 0x80 || s[i + 1] > 0x9F || (s[i + 2] & 0xC0) != 0x80) return 0;
            i += 3;
        } else if (c >= 0xEE && c <= 0xEF) {
            if (i + 2 >= len || (s[i + 1] & 0xC0) != 0x80 || (s[i + 2] & 0xC0) != 0x80) return 0;
            i += 3;
        } else if (c == 0xF0) {
            if (i + 3 >= len || s[i + 1] < 0x90 || s[i + 1] > 0xBF ||
                (s[i + 2] & 0xC0) != 0x80 || (s[i + 3] & 0xC0) != 0x80) return 0;
            i += 4;
        } else if (c >= 0xF1 && c <= 0xF3) {
            if (i + 3 >= len || (s[i + 1] & 0xC0) != 0x80 ||
                (s[i + 2] & 0xC0) != 0x80 || (s[i + 3] & 0xC0) != 0x80) return 0;
            i += 4;
        } else if (c == 0xF4) {
            if (i + 3 >= len || s[i + 1] < 0x80 || s[i + 1] > 0x8F ||
                (s[i + 2] & 0xC0) != 0x80 || (s[i + 3] & 0xC0) != 0x80) return 0;
            i += 4;
        } else {
            return 0;
        }
    }
    return 1;
}

static int utf8_scalar(const uint8_t *s, size_t len, size_t *pos, uint32_t *out) {
    if (*pos >= len) return 0;
    uint8_t c = s[*pos];
    uint32_t cp;
    size_t n;
    if (c < 0x80) {
        cp = c;
        n = 1;
    } else if (c >= 0xC2 && c <= 0xDF) {
        if (*pos + 1 >= len) return 0;
        cp = ((uint32_t)(c & 0x1F) << 6) | (uint32_t)(s[*pos + 1] & 0x3F);
        n = 2;
    } else if (c >= 0xE0 && c <= 0xEF) {
        if (*pos + 2 >= len) return 0;
        cp = ((uint32_t)(c & 0x0F) << 12) | ((uint32_t)(s[*pos + 1] & 0x3F) << 6) |
             (uint32_t)(s[*pos + 2] & 0x3F);
        n = 3;
    } else if (c >= 0xF0 && c <= 0xF4) {
        if (*pos + 3 >= len) return 0;
        cp = ((uint32_t)(c & 0x07) << 18) | ((uint32_t)(s[*pos + 1] & 0x3F) << 12) |
             ((uint32_t)(s[*pos + 2] & 0x3F) << 6) | (uint32_t)(s[*pos + 3] & 0x3F);
        n = 4;
    } else {
        return 0;
    }
    *pos += n;
    *out = cp;
    return 1;
}

uint16_t *wf_utf8_to_utf16(const char *s, size_t len, size_t *out_units) {
    if (out_units) *out_units = 0;
    if (!s && len > 0) return NULL;
    const uint8_t *bytes = (const uint8_t *)s;
    if (len > 0 && !wf_utf8_valid(bytes, len)) return NULL;
    size_t cap = len + 1;
    uint16_t *w = (uint16_t *)malloc(cap * sizeof(uint16_t));
    if (!w) return NULL;
    size_t pos = 0, n = 0;
    while (pos < len) {
        uint32_t cp = 0;
        if (!utf8_scalar(bytes, len, &pos, &cp)) {
            free(w);
            return NULL;
        }
        if (cp <= 0xFFFFu) {
            w[n++] = (uint16_t)cp;
        } else {
            cp -= 0x10000u;
            w[n++] = (uint16_t)(0xD800u + (cp >> 10));
            w[n++] = (uint16_t)(0xDC00u + (cp & 0x3FFu));
        }
    }
    w[n] = 0;
    if (out_units) *out_units = n;
    return w;
}

/* ---- Model strings --------------------------------------------------- */

void wf_str_free(WfStr *s) {
    if (!s) return;
    free(s->data);
    s->data = NULL;
    s->len = 0;
}

void wf_str_set(WfStr *s, const char *data, size_t len) {
    wf_str_free(s);
    if (!data || len == 0) return;
    char *p = (char *)malloc(len + 1);
    if (!p) return;
    size_t n = 0;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)data[i];
        /* Model strings are single-line labels; control bytes become spaces so
         * they can never inject terminal/tooltip/layout control characters. */
        if (c < 0x20 || c == 0x7F) c = ' ';
        p[n++] = (char)c;
    }
    p[n] = '\0';
    s->data = p;
    s->len = n;
}

void wf_model_init(WfModel *m) {
    if (m) memset(m, 0, sizeof(*m));
}

void wf_model_free(WfModel *m) {
    if (!m) return;
    wf_str_free(&m->menu_title);
    wf_str_free(&m->chip);
    wf_str_free(&m->ssid);
    wf_str_free(&m->meta);
    wf_str_free(&m->rssi);
    wf_str_free(&m->rssi_unit);
    wf_str_free(&m->auto_caption);
    wf_str_free(&m->nearby_chip);
    wf_str_free(&m->permission_title);
    wf_str_free(&m->permission_body);
    wf_str_free(&m->permission_button);
    wf_str_free(&m->notice);
    for (size_t i = 0; i < m->row_count; i++) {
        wf_str_free(&m->rows[i].ssid);
        wf_str_free(&m->rows[i].sub);
        wf_str_free(&m->rows[i].badge);
        wf_str_free(&m->rows[i].rssi);
        wf_str_free(&m->rows[i].rssi_unit);
    }
    free(m->rows);
    free(m->spark);
    memset(m, 0, sizeof(*m));
}

/* ---- JSON DOM -------------------------------------------------------- */

typedef enum { J_NULL, J_BOOL, J_NUM, J_STR, J_ARR, J_OBJ } JType;

typedef struct JVal JVal;
struct JVal {
    JType type;
    bool boolean;
    double number;
    int is_int;
    long long i64;
    char *str;
    size_t slen;
    JVal **items;
    char **keys;
    size_t *klens;
    size_t count;
};

typedef struct {
    const uint8_t *s;
    size_t len;
    size_t pos;
    int depth;
    size_t nodes;
    size_t string_bytes;
    int failed;
} Parser;

#define WF_JSON_MAX_DEPTH 32
#define WF_JSON_MAX_NODES 4096
#define WF_JSON_MAX_STRING_BYTES 131072u
#define WF_JSON_MAX_STRING_LEN 65536u

static void jval_free(JVal *v) {
    if (!v) return;
    free(v->str);
    for (size_t i = 0; i < v->count; i++) {
        if (v->items) jval_free(v->items[i]);
        if (v->keys) free(v->keys[i]);
    }
    free(v->items);
    free(v->keys);
    free(v->klens);
    free(v);
}

static void skip_ws(Parser *p) {
    while (p->pos < p->len) {
        uint8_t c = p->s[p->pos];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') p->pos++;
        else break;
    }
}

static int hex4(Parser *p, uint32_t *out) {
    if (p->pos + 4 > p->len) return 0;
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) {
        uint8_t c = p->s[p->pos + (size_t)i];
        uint32_t d;
        if (c >= '0' && c <= '9') d = (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f') d = (uint32_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = (uint32_t)(c - 'A' + 10);
        else return 0;
        v = (v << 4) | d;
    }
    p->pos += 4;
    *out = v;
    return 1;
}

static void push_utf8(char *buf, size_t *n, uint32_t cp) {
    if (cp <= 0x7F) {
        buf[(*n)++] = (char)cp;
    } else if (cp <= 0x7FF) {
        buf[(*n)++] = (char)(0xC0 | (cp >> 6));
        buf[(*n)++] = (char)(0x80 | (cp & 0x3F));
    } else if (cp <= 0xFFFF) {
        buf[(*n)++] = (char)(0xE0 | (cp >> 12));
        buf[(*n)++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        buf[(*n)++] = (char)(0x80 | (cp & 0x3F));
    } else {
        buf[(*n)++] = (char)(0xF0 | (cp >> 18));
        buf[(*n)++] = (char)(0x80 | ((cp >> 12) & 0x3F));
        buf[(*n)++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        buf[(*n)++] = (char)(0x80 | (cp & 0x3F));
    }
}

static char *parse_string_raw(Parser *p, size_t *out_len) {
    if (p->pos >= p->len || p->s[p->pos] != '"') {
        p->failed = 1;
        return NULL;
    }
    p->pos++;
    size_t cap = 64;
    size_t n = 0;
    char *buf = (char *)malloc(cap);
    if (!buf) {
        p->failed = 1;
        return NULL;
    }
    while (p->pos < p->len) {
        uint8_t c = p->s[p->pos++];
        if (c == '"') {
            buf[n] = '\0';
            *out_len = n;
            return buf;
        }
        if (c < 0x20) {
            free(buf);
            p->failed = 1;
            return NULL;
        }
        if (c == '\\') {
            if (p->pos >= p->len) {
                free(buf);
                p->failed = 1;
                return NULL;
            }
            uint8_t e = p->s[p->pos++];
            char tmp[4];
            size_t tlen = 0;
            if (e == '"' || e == '\\' || e == '/') {
                tmp[0] = (char)e;
                tlen = 1;
            } else if (e == 'b') {
                tmp[0] = '\b';
                tlen = 1;
            } else if (e == 'f') {
                tmp[0] = '\f';
                tlen = 1;
            } else if (e == 'n') {
                tmp[0] = '\n';
                tlen = 1;
            } else if (e == 'r') {
                tmp[0] = '\r';
                tlen = 1;
            } else if (e == 't') {
                tmp[0] = '\t';
                tlen = 1;
            } else if (e == 'u') {
                uint32_t cp = 0;
                if (!hex4(p, &cp)) {
                    free(buf);
                    p->failed = 1;
                    return NULL;
                }
                if (cp >= 0xD800u && cp <= 0xDBFFu) {
                    if (p->pos + 6 <= p->len && p->s[p->pos] == '\\' && p->s[p->pos + 1] == 'u') {
                        size_t save = p->pos;
                        p->pos += 2;
                        uint32_t lo = 0;
                        if (hex4(p, &lo) && lo >= 0xDC00u && lo <= 0xDFFFu) {
                            cp = 0x10000u + ((cp - 0xD800u) << 10) + (lo - 0xDC00u);
                        } else {
                            p->pos = save;
                            cp = 0xFFFDu;
                        }
                    } else {
                        cp = 0xFFFDu;
                    }
                } else if (cp >= 0xDC00u && cp <= 0xDFFFu) {
                    cp = 0xFFFDu;
                }
                push_utf8(tmp, &tlen, cp);
            } else {
                free(buf);
                p->failed = 1;
                return NULL;
            }
            if (n + tlen > WF_JSON_MAX_STRING_LEN) {
                free(buf);
                p->failed = 1;
                return NULL;
            }
            if (n + tlen + 1 > cap) {
                size_t ncap = cap * 2;
                while (ncap < n + tlen + 1) ncap *= 2;
                if (ncap > WF_JSON_MAX_STRING_LEN + 1) ncap = WF_JSON_MAX_STRING_LEN + 1;
                char *nb = (char *)realloc(buf, ncap);
                if (!nb) {
                    free(buf);
                    p->failed = 1;
                    return NULL;
                }
                buf = nb;
                cap = ncap;
            }
            for (size_t i = 0; i < tlen; i++) buf[n++] = tmp[i];
        } else {
            if (n + 1 >= WF_JSON_MAX_STRING_LEN) {
                free(buf);
                p->failed = 1;
                return NULL;
            }
            if (n + 2 > cap) {
                size_t ncap = cap * 2;
                if (ncap > WF_JSON_MAX_STRING_LEN + 1) ncap = WF_JSON_MAX_STRING_LEN + 1;
                char *nb = (char *)realloc(buf, ncap);
                if (!nb) {
                    free(buf);
                    p->failed = 1;
                    return NULL;
                }
                buf = nb;
                cap = ncap;
            }
            buf[n++] = (char)c;
        }
    }
    free(buf);
    p->failed = 1;
    return NULL;
}

static JVal *parse_value(Parser *p);

static JVal *new_val(Parser *p) {
    if (++p->nodes > WF_JSON_MAX_NODES) {
        p->failed = 1;
        return NULL;
    }
    JVal *v = (JVal *)calloc(1, sizeof(JVal));
    if (!v) p->failed = 1;
    return v;
}

static JVal *parse_number(Parser *p) {
    size_t start = p->pos;
    size_t i = p->pos;
    if (i < p->len && p->s[i] == '-') i++;
    if (i >= p->len) {
        p->failed = 1;
        return NULL;
    }
    if (p->s[i] == '0') {
        i++;
        if (i < p->len && p->s[i] >= '0' && p->s[i] <= '9') {
            p->failed = 1;
            return NULL;
        }
    } else if (p->s[i] >= '1' && p->s[i] <= '9') {
        while (i < p->len && p->s[i] >= '0' && p->s[i] <= '9') i++;
    } else {
        p->failed = 1;
        return NULL;
    }
    int is_int = 1;
    if (i < p->len && p->s[i] == '.') {
        is_int = 0;
        i++;
        if (i >= p->len || p->s[i] < '0' || p->s[i] > '9') {
            p->failed = 1;
            return NULL;
        }
        while (i < p->len && p->s[i] >= '0' && p->s[i] <= '9') i++;
    }
    if (i < p->len && (p->s[i] == 'e' || p->s[i] == 'E')) {
        is_int = 0;
        i++;
        if (i < p->len && (p->s[i] == '+' || p->s[i] == '-')) i++;
        if (i >= p->len || p->s[i] < '0' || p->s[i] > '9') {
            p->failed = 1;
            return NULL;
        }
        while (i < p->len && p->s[i] >= '0' && p->s[i] <= '9') i++;
    }
    size_t n = i - start;
    if (n == 0 || n >= 100) {
        p->failed = 1;
        return NULL;
    }
    char tmp[100];
    memcpy(tmp, p->s + start, n);
    tmp[n] = '\0';
    char *end = NULL;
    double d = strtod(tmp, &end);
    if (!end || *end != '\0' || !isfinite(d)) {
        p->failed = 1;
        return NULL;
    }
    JVal *v = new_val(p);
    if (!v) return NULL;
    v->type = J_NUM;
    v->number = d;
    if (is_int) {
        char *iend = NULL;
        long long ll = strtoll(tmp, &iend, 10);
        if (iend && *iend == '\0') {
            v->is_int = 1;
            v->i64 = ll;
        }
    }
    p->pos = i;
    return v;
}

static JVal *parse_array(Parser *p) {
    if (p->depth >= WF_JSON_MAX_DEPTH) {
        p->failed = 1;
        return NULL;
    }
    p->depth++;
    p->pos++; /* [ */
    JVal *v = new_val(p);
    if (!v) {
        p->depth--;
        return NULL;
    }
    v->type = J_ARR;
    skip_ws(p);
    if (p->pos < p->len && p->s[p->pos] == ']') {
        p->pos++;
        p->depth--;
        return v;
    }
    for (;;) {
        skip_ws(p);
        JVal *item = parse_value(p);
        if (!item || p->failed) {
            jval_free(item);
            jval_free(v);
            p->depth--;
            return NULL;
        }
        JVal **ni = (JVal **)realloc(v->items, (v->count + 1) * sizeof(JVal *));
        if (!ni) {
            jval_free(item);
            jval_free(v);
            p->failed = 1;
            p->depth--;
            return NULL;
        }
        v->items = ni;
        v->items[v->count++] = item;
        skip_ws(p);
        if (p->pos < p->len && p->s[p->pos] == ',') {
            p->pos++;
            continue;
        }
        if (p->pos < p->len && p->s[p->pos] == ']') {
            p->pos++;
            break;
        }
        jval_free(v);
        p->failed = 1;
        p->depth--;
        return NULL;
    }
    p->depth--;
    return v;
}

static JVal *parse_object(Parser *p) {
    if (p->depth >= WF_JSON_MAX_DEPTH) {
        p->failed = 1;
        return NULL;
    }
    p->depth++;
    p->pos++; /* { */
    JVal *v = new_val(p);
    if (!v) {
        p->depth--;
        return NULL;
    }
    v->type = J_OBJ;
    skip_ws(p);
    if (p->pos < p->len && p->s[p->pos] == '}') {
        p->pos++;
        p->depth--;
        return v;
    }
    for (;;) {
        skip_ws(p);
        size_t klen = 0;
        char *key = parse_string_raw(p, &klen);
        if (!key || p->failed) {
            free(key);
            jval_free(v);
            p->depth--;
            return NULL;
        }
        skip_ws(p);
        if (p->pos >= p->len || p->s[p->pos] != ':') {
            free(key);
            jval_free(v);
            p->failed = 1;
            p->depth--;
            return NULL;
        }
        p->pos++;
        skip_ws(p);
        JVal *item = parse_value(p);
        if (!item || p->failed) {
            free(key);
            jval_free(item);
            jval_free(v);
            p->depth--;
            return NULL;
        }
        JVal **ni = (JVal **)realloc(v->items, (v->count + 1) * sizeof(JVal *));
        char **nk = (char **)realloc(v->keys, (v->count + 1) * sizeof(char *));
        size_t *nl = (size_t *)realloc(v->klens, (v->count + 1) * sizeof(size_t));
        if (!ni || !nk || !nl) {
            if (ni) v->items = ni;
            if (nk) v->keys = nk;
            if (nl) v->klens = nl;
            free(key);
            jval_free(item);
            jval_free(v);
            p->failed = 1;
            p->depth--;
            return NULL;
        }
        v->items = ni;
        v->keys = nk;
        v->klens = nl;
        v->keys[v->count] = key;
        v->klens[v->count] = klen;
        v->items[v->count] = item;
        v->count++;
        skip_ws(p);
        if (p->pos < p->len && p->s[p->pos] == ',') {
            p->pos++;
            continue;
        }
        if (p->pos < p->len && p->s[p->pos] == '}') {
            p->pos++;
            break;
        }
        jval_free(v);
        p->failed = 1;
        p->depth--;
        return NULL;
    }
    p->depth--;
    return v;
}

static JVal *parse_value(Parser *p) {
    if (p->failed) return NULL;
    skip_ws(p);
    if (p->pos >= p->len) {
        p->failed = 1;
        return NULL;
    }
    uint8_t c = p->s[p->pos];
    if (c == '{') return parse_object(p);
    if (c == '[') return parse_array(p);
    if (c == '"') {
        size_t slen = 0;
        char *s = parse_string_raw(p, &slen);
        if (!s || p->failed) {
            free(s);
            return NULL;
        }
        if (p->string_bytes + slen > WF_JSON_MAX_STRING_BYTES) {
            free(s);
            p->failed = 1;
            return NULL;
        }
        p->string_bytes += slen;
        JVal *v = new_val(p);
        if (!v) {
            free(s);
            return NULL;
        }
        v->type = J_STR;
        v->str = s;
        v->slen = slen;
        return v;
    }
    if (c == '-' || (c >= '0' && c <= '9')) return parse_number(p);
    if (p->pos + 4 <= p->len && memcmp(p->s + p->pos, "true", 4) == 0) {
        p->pos += 4;
        JVal *v = new_val(p);
        if (!v) return NULL;
        v->type = J_BOOL;
        v->boolean = true;
        return v;
    }
    if (p->pos + 5 <= p->len && memcmp(p->s + p->pos, "false", 5) == 0) {
        p->pos += 5;
        JVal *v = new_val(p);
        if (!v) return NULL;
        v->type = J_BOOL;
        v->boolean = false;
        return v;
    }
    if (p->pos + 4 <= p->len && memcmp(p->s + p->pos, "null", 4) == 0) {
        p->pos += 4;
        JVal *v = new_val(p);
        if (!v) return NULL;
        v->type = J_NULL;
        return v;
    }
    p->failed = 1;
    return NULL;
}

/* ---- Map the DOM onto WfModel --------------------------------------- */

static const JVal *obj_get(const JVal *obj, const char *key) {
    if (!obj || obj->type != J_OBJ) return NULL;
    size_t klen = strlen(key);
    const JVal *found = NULL;
    for (size_t i = 0; i < obj->count; i++) {
        if (obj->klens[i] == klen && memcmp(obj->keys[i], key, klen) == 0) found = obj->items[i];
    }
    return found;
}

static int val_is_str(const JVal *v, const char *lit) {
    if (!v || v->type != J_STR) return 0;
    size_t n = strlen(lit);
    return v->slen == n && memcmp(v->str, lit, n) == 0;
}

static void set_str_field(WfStr *dst, const JVal *v) {
    if (v && v->type == J_STR) wf_str_set(dst, v->str, v->slen);
}

static bool get_bool_field(const JVal *v) {
    return (v && v->type == J_BOOL) ? v->boolean : false;
}

static int parse_row(const JVal *obj, WfRow *row) {
    if (!obj || obj->type != J_OBJ || !row) return 0;
    memset(row, 0, sizeof(*row));
    set_str_field(&row->ssid, obj_get(obj, "ssid"));
    set_str_field(&row->sub, obj_get(obj, "sub"));
    set_str_field(&row->badge, obj_get(obj, "badge"));
    set_str_field(&row->rssi, obj_get(obj, "rssi"));
    set_str_field(&row->rssi_unit, obj_get(obj, "rssi_unit"));
    const JVal *bars = obj_get(obj, "bars");
    if (bars && bars->type == J_NUM && bars->is_int) {
        long long b = bars->i64;
        if (b < 0) b = 0;
        if (b > 4) b = 4;
        row->bars = (int)b;
    }
    const JVal *tone = obj_get(obj, "tone");
    if (val_is_str(tone, "accent")) row->tone = 1;
    else if (val_is_str(tone, "weak")) row->tone = 2;
    else row->tone = 0;
    row->current = get_bool_field(obj_get(obj, "current"));
    row->best = get_bool_field(obj_get(obj, "best"));
    return 1;
}

int wf_model_parse(const uint8_t *json, uint64_t len, WfModel *out) {
    if (!json || len == 0 || !out || len > 2u * 1024u * 1024u) return 0;
    wf_model_init(out);
    if (!wf_utf8_valid(json, (size_t)len)) return 0;

    Parser p;
    memset(&p, 0, sizeof(p));
    p.s = json;
    p.len = (size_t)len;
    JVal *root = parse_value(&p);
    skip_ws(&p);
    if (!root || p.failed || p.pos != p.len || root->type != J_OBJ) {
        jval_free(root);
        wf_model_free(out);
        return 0;
    }

    out->mode_live = val_is_str(obj_get(root, "mode"), "live");
    set_str_field(&out->menu_title, obj_get(root, "menu_title"));
    set_str_field(&out->chip, obj_get(root, "chip"));
    const JVal *ct = obj_get(root, "chip_tone");
    if (val_is_str(ct, "warn")) out->chip_tone = 1;
    else if (val_is_str(ct, "muted")) out->chip_tone = 2;
    else out->chip_tone = 0;

    set_str_field(&out->ssid, obj_get(root, "ssid"));
    set_str_field(&out->meta, obj_get(root, "meta"));
    set_str_field(&out->rssi, obj_get(root, "rssi"));
    set_str_field(&out->rssi_unit, obj_get(root, "rssi_unit"));
    out->mood_weak = val_is_str(obj_get(root, "mood"), "weak");

    const JVal *spark = obj_get(root, "spark");
    if (spark && spark->type == J_ARR && spark->count > 0) {
        size_t cap = spark->count > 512 ? 512 : spark->count;
        out->spark = (double *)malloc(cap * sizeof(double));
        if (!out->spark) {
            jval_free(root);
            wf_model_free(out);
            return 0;
        }
        for (size_t i = 0; i < spark->count && out->spark_count < cap; i++) {
            if (spark->items[i] && spark->items[i]->type == J_NUM) {
                double v = spark->items[i]->number;
                if (!isfinite(v)) continue;
                /* Sparkline samples are dBm history; clamp hostile finite
                 * values so range math in the renderer cannot overflow. */
                if (v < -1000000.0) v = -1000000.0;
                if (v > 1000000.0) v = 1000000.0;
                out->spark[out->spark_count++] = v;
            }
        }
    }

    out->auto_on = get_bool_field(obj_get(root, "auto_on"));
    set_str_field(&out->auto_caption, obj_get(root, "auto_caption"));
    set_str_field(&out->nearby_chip, obj_get(root, "nearby_chip"));

    const JVal *rows = obj_get(root, "rows");
    if (rows && rows->type == J_ARR && rows->count > 0) {
        size_t cap = rows->count > 128 ? 128 : rows->count;
        out->rows = (WfRow *)calloc(cap, sizeof(WfRow));
        if (!out->rows) {
            jval_free(root);
            wf_model_free(out);
            return 0;
        }
        for (size_t i = 0; i < rows->count && out->row_count < cap; i++) {
            if (parse_row(rows->items[i], &out->rows[out->row_count])) {
                out->row_count++;
            }
        }
    }

    out->login_on = get_bool_field(obj_get(root, "login_on"));
    set_str_field(&out->permission_title, obj_get(root, "permission_title"));
    set_str_field(&out->permission_body, obj_get(root, "permission_body"));
    set_str_field(&out->permission_button, obj_get(root, "permission_button"));
    set_str_field(&out->notice, obj_get(root, "notice"));

    jval_free(root);
    return 1;
}
