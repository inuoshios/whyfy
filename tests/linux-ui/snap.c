/* Renders fixed UI JSON to PNG with the real ui_draw.c code (test tool). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <gtk/gtk.h>
#include "ui_test.h"

static uint8_t *read_file(const char *path, size_t *len_out) {
    FILE *f = fopen(path, "rb");
    if (f == NULL) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long n = ftell(f);
    if (n < 0) { fclose(f); return NULL; }
    rewind(f);
    uint8_t *buf = malloc((size_t)n + 1);
    if (buf == NULL) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)n, f);
    fclose(f);
    if (got != (size_t)n) { free(buf); return NULL; }
    buf[n] = 0;
    *len_out = (size_t)n;
    return buf;
}

int main(int argc, char **argv) {
    if (argc < 5) {
        fprintf(stderr, "usage: %s <json> <out.png> <light|dark> [scale] [margin]\n", argv[0]);
        return 2;
    }
    if (!gtk_init_check(NULL, NULL)) {
        fprintf(stderr, "cannot open display\n");
        return 3;
    }
    size_t len = 0;
    uint8_t *json = read_file(argv[1], &len);
    if (json == NULL) {
        fprintf(stderr, "cannot read %s\n", argv[1]);
        return 2;
    }
    int dark = strcmp(argv[3], "dark") == 0;
    int scale = argc > 4 ? atoi(argv[4]) : 2;
    int margin = argc > 5 ? atoi(argv[5]) : 40;
    int rc = wf_ui_test_render_png(json, len, argv[2], dark, scale, margin);
    free(json);
    if (rc != 0) {
        fprintf(stderr, "render failed: %d\n", rc);
    }
    return rc;
}
