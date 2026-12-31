/* Linux system backend for the wf_* contract in native/whyfy.h.
 *
 * - Logs are appended to the caller-supplied file with local timestamps.
 * - Opening logs launches xdg-open without a shell and without blocking.
 * - Start at login uses an XDG autostart .desktop file.
 * - Single instance uses an flock()ed lock file; the kernel releases the lock
 *   on process exit or crash, so no stale-pid cleanup is needed.
 * - Linux has no location-permission settings for Wi-Fi names.
 */
#define _GNU_SOURCE

#include "../whyfy.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static char *wf_slice_to_cstr(const uint8_t *bytes, uint64_t len) {
    if (bytes == NULL || len == 0 || len > (uint64_t)(SIZE_MAX - 1u)) {
        return NULL;
    }
    if (memchr(bytes, '\0', (size_t)len) != NULL) {
        return NULL;
    }
    char *out = malloc((size_t)len + 1u);
    if (out == NULL) {
        return NULL;
    }
    memcpy(out, bytes, (size_t)len);
    out[len] = '\0';
    return out;
}

static char *wf_join_path(const char *a, const char *b) {
    if (a == NULL || b == NULL) {
        return NULL;
    }
    size_t alen = strlen(a);
    size_t blen = strlen(b);
    if (alen > SIZE_MAX - blen - 2u) {
        return NULL;
    }
    char *out = malloc(alen + blen + 2u);
    if (out == NULL) {
        return NULL;
    }
    memcpy(out, a, alen);
    size_t pos = alen;
    if (pos == 0 || out[pos - 1u] != '/') {
        out[pos++] = '/';
    }
    memcpy(out + pos, b, blen);
    out[pos + blen] = '\0';
    return out;
}

static int wf_is_abs(const char *path) {
    return path != NULL && path[0] == '/';
}

static int wf_mkdir_parents(const char *path, mode_t mode) {
    if (path == NULL) {
        return -1;
    }
    const char *slash = strrchr(path, '/');
    if (slash == NULL || slash == path) {
        return 0;
    }
    size_t plen = (size_t)(slash - path);
    if (plen == 0 || plen >= SIZE_MAX) {
        return -1;
    }
    char *parent = malloc(plen + 1u);
    if (parent == NULL) {
        return -1;
    }
    memcpy(parent, path, plen);
    parent[plen] = '\0';
    for (size_t i = 1u; i <= plen; i++) {
        if (parent[i] == '/' || parent[i] == '\0') {
            char saved = parent[i];
            parent[i] = '\0';
            if (parent[0] != '\0') {
                if (mkdir(parent, mode) != 0 && errno != EEXIST) {
                    free(parent);
                    return -1;
                }
                struct stat st;
                if (stat(parent, &st) != 0 || !S_ISDIR(st.st_mode)) {
                    free(parent);
                    return -1;
                }
            }
            parent[i] = saved;
        }
    }
    free(parent);
    return 0;
}

static int wf_write_all(int fd, const void *buf, size_t len) {
    const uint8_t *p = (const uint8_t *)buf;
    while (len > 0) {
        ssize_t n = write(fd, p, len);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (n == 0) {
            return -1;
        }
        p += (size_t)n;
        len -= (size_t)n;
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Logs                                                                       */
/* ------------------------------------------------------------------------- */

/* Replace C0/DEL/C1 controls, line/paragraph separators and invalid UTF-8 so
 * a log line can never inject a new line or a terminal escape sequence. */
static size_t wf_sanitize_log_line(const uint8_t *line, size_t len, uint8_t *out) {
    size_t in = 0;
    size_t pos = 0;
    while (in < len) {
        uint8_t c = line[in];
        if (c < 0x80u) {
            if (c < 0x20u || c == 0x7Fu) {
                out[pos++] = (uint8_t)' ';
            } else {
                out[pos++] = c;
            }
            in++;
            continue;
        }
        uint32_t cp = 0;
        size_t n = 0;
        if (c >= 0xC2u && c <= 0xDFu && in + 1u < len &&
            (line[in + 1u] & 0xC0u) == 0x80u) {
            cp = ((uint32_t)(c & 0x1Fu) << 6) | (uint32_t)(line[in + 1u] & 0x3Fu);
            n = 2u;
        } else if (c == 0xE0u && in + 2u < len && line[in + 1u] >= 0xA0u &&
                   line[in + 1u] <= 0xBFu && (line[in + 2u] & 0xC0u) == 0x80u) {
            cp = ((uint32_t)(c & 0x0Fu) << 12) |
                 ((uint32_t)(line[in + 1u] & 0x3Fu) << 6) |
                 (uint32_t)(line[in + 2u] & 0x3Fu);
            n = 3u;
        } else if (((c >= 0xE1u && c <= 0xECu) || (c >= 0xEEu && c <= 0xEFu)) &&
                   in + 2u < len && (line[in + 1u] & 0xC0u) == 0x80u &&
                   (line[in + 2u] & 0xC0u) == 0x80u) {
            cp = ((uint32_t)(c & 0x0Fu) << 12) |
                 ((uint32_t)(line[in + 1u] & 0x3Fu) << 6) |
                 (uint32_t)(line[in + 2u] & 0x3Fu);
            n = 3u;
        } else if (c == 0xEDu && in + 2u < len && line[in + 1u] >= 0x80u &&
                   line[in + 1u] <= 0x9Fu && (line[in + 2u] & 0xC0u) == 0x80u) {
            cp = ((uint32_t)(c & 0x0Fu) << 12) |
                 ((uint32_t)(line[in + 1u] & 0x3Fu) << 6) |
                 (uint32_t)(line[in + 2u] & 0x3Fu);
            n = 3u;
        } else if (c == 0xF0u && in + 3u < len && line[in + 1u] >= 0x90u &&
                   line[in + 1u] <= 0xBFu && (line[in + 2u] & 0xC0u) == 0x80u &&
                   (line[in + 3u] & 0xC0u) == 0x80u) {
            cp = ((uint32_t)(c & 0x07u) << 18) |
                 ((uint32_t)(line[in + 1u] & 0x3Fu) << 12) |
                 ((uint32_t)(line[in + 2u] & 0x3Fu) << 6) |
                 (uint32_t)(line[in + 3u] & 0x3Fu);
            n = 4u;
        } else if ((c >= 0xF1u && c <= 0xF3u) && in + 3u < len &&
                   (line[in + 1u] & 0xC0u) == 0x80u &&
                   (line[in + 2u] & 0xC0u) == 0x80u &&
                   (line[in + 3u] & 0xC0u) == 0x80u) {
            cp = ((uint32_t)(c & 0x07u) << 18) |
                 ((uint32_t)(line[in + 1u] & 0x3Fu) << 12) |
                 ((uint32_t)(line[in + 2u] & 0x3Fu) << 6) |
                 (uint32_t)(line[in + 3u] & 0x3Fu);
            n = 4u;
        } else if (c == 0xF4u && in + 3u < len && line[in + 1u] >= 0x80u &&
                   line[in + 1u] <= 0x8Fu && (line[in + 2u] & 0xC0u) == 0x80u &&
                   (line[in + 3u] & 0xC0u) == 0x80u) {
            cp = ((uint32_t)(c & 0x07u) << 18) |
                 ((uint32_t)(line[in + 1u] & 0x3Fu) << 12) |
                 ((uint32_t)(line[in + 2u] & 0x3Fu) << 6) |
                 (uint32_t)(line[in + 3u] & 0x3Fu);
            n = 4u;
        }
        if (n == 0) {
            out[pos++] = (uint8_t)'?';
            in++;
            continue;
        }
        if (cp <= 0x9Fu || cp == 0x2028u || cp == 0x2029u) {
            out[pos++] = (uint8_t)' ';
        } else {
            memcpy(out + pos, line + in, n);
            pos += n;
        }
        in += n;
    }
    return pos;
}

void wf_log_append(const uint8_t *path, uint64_t path_len,
                   const uint8_t *line, uint64_t line_len) {
    char *file_path = wf_slice_to_cstr(path, path_len);
    if (file_path == NULL) {
        return;
    }
    if (line_len > (uint64_t)(SIZE_MAX - 64u) || (line == NULL && line_len > 0)) {
        free(file_path);
        return;
    }
    uint8_t *clean = NULL;
    size_t clean_len = 0;
    if (line_len > 0) {
        clean = malloc((size_t)line_len);
        if (clean == NULL) {
            free(file_path);
            return;
        }
        clean_len = wf_sanitize_log_line(line, (size_t)line_len, clean);
    }
    if (wf_mkdir_parents(file_path, 0755) != 0) {
        free(clean);
        free(file_path);
        return;
    }
    int fd = open(file_path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    free(file_path);
    if (fd < 0) {
        free(clean);
        return;
    }

    char stamp[32];
    size_t stamp_len = 0;
    time_t now = time(NULL);
    struct tm local;
    if (now != (time_t)-1 && localtime_r(&now, &local) != NULL) {
        /* Numeric fields keep the en_US_POSIX-style ASCII format in every locale. */
        int n = snprintf(stamp, sizeof(stamp), "%04d-%02d-%02d %02d:%02d:%02d",
                         local.tm_year + 1900, local.tm_mon + 1, local.tm_mday,
                         local.tm_hour, local.tm_min, local.tm_sec);
        if (n > 0 && (size_t)n < sizeof(stamp)) {
            stamp_len = (size_t)n;
        }
    }
    if (stamp_len == 0) {
        static const char fallback[] = "1970-01-01 00:00:00";
        memcpy(stamp, fallback, sizeof(fallback) - 1u);
        stamp_len = sizeof(fallback) - 1u;
    }

    size_t total = stamp_len + 1u + clean_len + 1u;
    char *entry = malloc(total);
    if (entry != NULL) {
        memcpy(entry, stamp, stamp_len);
        entry[stamp_len] = ' ';
        if (clean_len > 0) {
            memcpy(entry + stamp_len + 1u, clean, clean_len);
        }
        entry[stamp_len + 1u + clean_len] = '\n';
        (void)wf_write_all(fd, entry, total);
        free(entry);
    } else {
        (void)wf_write_all(fd, stamp, stamp_len);
        (void)wf_write_all(fd, " ", 1u);
        if (clean_len > 0) {
            (void)wf_write_all(fd, clean, clean_len);
        }
        (void)wf_write_all(fd, "\n", 1u);
    }
    free(clean);
    (void)close(fd);
}

static int wf_find_in_path(const char *name, char *out, size_t cap) {
    const char *path = getenv("PATH");
    if (name == NULL || out == NULL || cap == 0 || path == NULL) {
        return -1;
    }
    const char *p = path;
    for (;;) {
        const char *colon = strchr(p, ':');
        size_t dlen = colon != NULL ? (size_t)(colon - p) : strlen(p);
        char *candidate = NULL;
        if (dlen == 0) {
            candidate = wf_join_path(".", name);
        } else {
            char *dir = malloc(dlen + 1u);
            if (dir != NULL) {
                memcpy(dir, p, dlen);
                dir[dlen] = '\0';
                candidate = wf_join_path(dir, name);
                free(dir);
            }
        }
        if (candidate != NULL) {
            struct stat st;
            if (stat(candidate, &st) == 0 && S_ISREG(st.st_mode) &&
                access(candidate, X_OK) == 0) {
                size_t clen = strlen(candidate);
                if (clen < cap) {
                    memcpy(out, candidate, clen + 1u);
                    free(candidate);
                    return 0;
                }
            }
            free(candidate);
        }
        if (colon == NULL) {
            break;
        }
        p = colon + 1;
    }
    return -1;
}

int32_t wf_open_logs(const uint8_t *path, uint64_t len) {
    char *file_path = wf_slice_to_cstr(path, len);
    if (file_path == NULL) {
        return -1;
    }
    (void)wf_mkdir_parents(file_path, 0755);
    int fd = open(file_path, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
    if (fd >= 0) {
        (void)close(fd);
    }
    struct stat st;
    if (stat(file_path, &st) != 0 || !S_ISREG(st.st_mode)) {
        free(file_path);
        return -1;
    }
    char opener[PATH_MAX];
    if (wf_find_in_path("xdg-open", opener, sizeof(opener)) != 0) {
        free(file_path);
        return -1;
    }
    pid_t pid = fork();
    if (pid < 0) {
        free(file_path);
        return -1;
    }
    if (pid == 0) {
        (void)setsid();
        pid_t grandchild = fork();
        if (grandchild < 0) {
            _exit(127);
        }
        if (grandchild > 0) {
            _exit(0);
        }
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            (void)dup2(devnull, STDIN_FILENO);
            (void)dup2(devnull, STDOUT_FILENO);
            (void)dup2(devnull, STDERR_FILENO);
            if (devnull > STDERR_FILENO) {
                (void)close(devnull);
            }
        }
        execl(opener, "xdg-open", file_path, (char *)NULL);
        _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) {
            free(file_path);
            return -1;
        }
    }
    free(file_path);
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        return -1;
    }
    return 0;
}

int32_t wf_open_location_settings(void) {
    /* Linux Wi-Fi names are not gated by an OS location privacy permission. */
    return -1;
}

/* ------------------------------------------------------------------------- */
/* Start at login (XDG autostart)                                             */
/* ------------------------------------------------------------------------- */

static char *wf_autostart_path(void) {
    const char *cfg = getenv("XDG_CONFIG_HOME");
    char *base = NULL;
    if (wf_is_abs(cfg)) {
        base = strdup(cfg);
    } else {
        const char *home = getenv("HOME");
        if (!wf_is_abs(home)) {
            return NULL;
        }
        base = wf_join_path(home, ".config");
    }
    if (base == NULL) {
        return NULL;
    }
    char *dir = wf_join_path(base, "autostart");
    free(base);
    if (dir == NULL) {
        return NULL;
    }
    char *file = wf_join_path(dir, "whyfy.desktop");
    free(dir);
    return file;
}

static char *wf_expected_target_path(void) {
    const char *appimage = getenv("APPIMAGE");
    if (appimage != NULL && appimage[0] != '\0') {
        if (appimage[0] != '/' || strchr(appimage, '\n') != NULL ||
            strchr(appimage, '\r') != NULL) {
            return NULL;
        }
        return strdup(appimage);
    }
    char exe[PATH_MAX];
    ssize_t n = readlink("/proc/self/exe", exe, sizeof(exe) - 1u);
    if (n <= 0 || (size_t)n >= sizeof(exe)) {
        return NULL;
    }
    exe[n] = '\0';
    if (exe[0] != '/') {
        return NULL;
    }
    return strdup(exe);
}

/* Decode the Desktop Entry string layer (backslash escapes in key values). */
static int wf_desktop_value_decode(const char *value, char **out) {
    size_t len = strlen(value);
    char *buf = malloc(len + 1u);
    if (buf == NULL) {
        return -1;
    }
    size_t pos = 0;
    for (size_t i = 0; i < len; i++) {
        char c = value[i];
        if (c != '\\' || i + 1u >= len) {
            buf[pos++] = c;
            continue;
        }
        char next = value[++i];
        switch (next) {
            case 's': buf[pos++] = ' '; break;
            case 'n': buf[pos++] = '\n'; break;
            case 't': buf[pos++] = '\t'; break;
            case 'r': buf[pos++] = '\r'; break;
            case '\\': buf[pos++] = '\\'; break;
            default:
                buf[pos++] = '\\';
                buf[pos++] = next;
                break;
        }
    }
    buf[pos] = '\0';
    *out = buf;
    return 0;
}

/* Parse the first Exec argument after desktop-file-layer decoding. */
static int wf_exec_first_arg(const char *exec_value, char **out) {
    size_t len = strlen(exec_value);
    size_t cap = len + 1u;
    char *arg = malloc(cap);
    if (arg == NULL) {
        return -1;
    }
    size_t pos = 0;
    size_t i = 0;
    while (i < len && (exec_value[i] == ' ' || exec_value[i] == '\t')) {
        i++;
    }
    if (i >= len) {
        free(arg);
        return -1;
    }
    int quoted = 0;
    if (exec_value[i] == '"') {
        quoted = 1;
        i++;
    }
    int closed = 0;
    while (i < len) {
        char c = exec_value[i];
        if (quoted) {
            if (c == '"') {
                i++;
                closed = 1;
                break;
            }
        } else if (c == ' ' || c == '\t') {
            break;
        }
        if (c == '\\' && i + 1u < len) {
            char next = exec_value[i + 1u];
            arg[pos++] = next;
            i += 2u;
            continue;
        }
        if (c == '%' && i + 1u < len) {
            char next = exec_value[i + 1u];
            if (next == '%') {
                arg[pos++] = '%';
                i += 2u;
                continue;
            }
            if (next == 'f' || next == 'F' || next == 'u' || next == 'U' ||
                next == 'd' || next == 'D' || next == 'n' || next == 'N' ||
                next == 'i' || next == 'c' || next == 'k' || next == 'v' ||
                next == 'm') {
                i += 2u;
                continue;
            }
        }
        arg[pos++] = c;
        i++;
    }
    if (quoted && !closed) {
        free(arg);
        return -1;
    }
    arg[pos] = '\0';
    if (pos == 0) {
        free(arg);
        return -1;
    }
    *out = arg;
    return 0;
}

int32_t wf_login_item_status(void) {
    char *path = wf_autostart_path();
    if (path == NULL) {
        return WF_LOGIN_UNAVAILABLE;
    }
    char *expected = wf_expected_target_path();
    if (expected == NULL) {
        free(path);
        return WF_LOGIN_UNAVAILABLE;
    }
    if (access(expected, X_OK) != 0) {
        free(expected);
        free(path);
        return WF_LOGIN_NOT_REGISTERED;
    }
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    free(path);
    if (fd < 0) {
        free(expected);
        if (errno == ENOENT) {
            return WF_LOGIN_NOT_REGISTERED;
        }
        return WF_LOGIN_UNAVAILABLE;
    }
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        (void)close(fd);
        free(expected);
        return WF_LOGIN_NOT_REGISTERED;
    }
    char buf[65536];
    size_t used = 0;
    while (used < sizeof(buf)) {
        ssize_t n = read(fd, buf + used, sizeof(buf) - used);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            (void)close(fd);
            free(expected);
            return WF_LOGIN_UNAVAILABLE;
        }
        if (n == 0) {
            break;
        }
        used += (size_t)n;
    }
    (void)close(fd);

    int desktop_section = 0;
    int disabled = 0;
    char *exec_value = NULL;
    size_t start = 0;
    while (start < used) {
        size_t end = start;
        while (end < used && buf[end] != '\n' && buf[end] != '\r') {
            end++;
        }
        size_t line_len = end - start;
        while (line_len > 0 && (buf[start] == ' ' || buf[start] == '\t')) {
            start++;
            line_len--;
        }
        while (line_len > 0 && (buf[start + line_len - 1u] == ' ' ||
                                buf[start + line_len - 1u] == '\t')) {
            line_len--;
        }
        if (line_len >= 2u && buf[start] == '[' && buf[start + line_len - 1u] == ']') {
            desktop_section = (line_len == 15u &&
                               memcmp(buf + start, "[Desktop Entry]", 15u) == 0);
        } else if (desktop_section && line_len > 0) {
            const char *eq = memchr(buf + start, '=', line_len);
            if (eq != NULL) {
                size_t key_len = (size_t)(eq - (buf + start));
                while (key_len > 0 && (buf[start + key_len - 1u] == ' ' ||
                                       buf[start + key_len - 1u] == '\t')) {
                    key_len--;
                }
                const char *val = eq + 1;
                size_t val_len = line_len - (size_t)(val - (buf + start));
                while (val_len > 0 && (*val == ' ' || *val == '\t')) {
                    val++;
                    val_len--;
                }
                static const char exec_key[] = "Exec";
                static const char hidden_key[] = "Hidden";
                static const char autostart_key[] = "X-GNOME-Autostart-enabled";
                if (key_len == sizeof(exec_key) - 1u &&
                    memcmp(buf + start, exec_key, key_len) == 0 && exec_value == NULL) {
                    exec_value = malloc(val_len + 1u);
                    if (exec_value != NULL) {
                        memcpy(exec_value, val, val_len);
                        exec_value[val_len] = '\0';
                    }
                } else if (key_len == sizeof(hidden_key) - 1u &&
                           memcmp(buf + start, hidden_key, key_len) == 0) {
                    if (val_len == 4u && memcmp(val, "true", 4u) == 0) {
                        disabled = 1;
                    }
                } else if (key_len == sizeof(autostart_key) - 1u &&
                           memcmp(buf + start, autostart_key, key_len) == 0) {
                    if (val_len == 5u && memcmp(val, "false", 5u) == 0) {
                        disabled = 1;
                    }
                }
            }
        }
        start = end;
        while (start < used && (buf[start] == '\n' || buf[start] == '\r')) {
            start++;
        }
    }

    int enabled = 0;
    if (!disabled && exec_value != NULL) {
        char *decoded = NULL;
        if (wf_desktop_value_decode(exec_value, &decoded) == 0) {
            char *program = NULL;
            if (wf_exec_first_arg(decoded, &program) == 0) {
                if (strcmp(program, expected) == 0 && access(program, X_OK) == 0) {
                    enabled = 1;
                }
                free(program);
            }
            free(decoded);
        }
    }
    free(exec_value);
    free(expected);
    return enabled ? WF_LOGIN_ENABLED : WF_LOGIN_NOT_REGISTERED;
}

/* Two-layer Desktop Entry escaping for the Exec value:
 *  1. Exec quoting: double-quote and escape " \ ` $ with backslashes, and
 *     double literal percent signs.
 *  2. Desktop Entry string layer: every backslash in the resulting value is
 *     itself escaped as \\ in the file.
 */
static char *wf_exec_quote(const char *path) {
    if (path == NULL) {
        return NULL;
    }
    size_t len = strlen(path);
    if (len == 0 || len > 65536u) {
        return NULL;
    }
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)path[i];
        if (c < 0x20u || c == 0x7fu) {
            return NULL;
        }
    }
    if (len > (SIZE_MAX - 8u) / 4u) {
        return NULL;
    }
    char *layer1 = malloc(len * 2u + 4u);
    if (layer1 == NULL) {
        return NULL;
    }
    size_t p1 = 0;
    layer1[p1++] = '"';
    for (size_t i = 0; i < len; i++) {
        char c = path[i];
        if (c == '"' || c == '\\' || c == '`' || c == '$') {
            layer1[p1++] = '\\';
            layer1[p1++] = c;
        } else if (c == '%') {
            layer1[p1++] = '%';
            layer1[p1++] = '%';
        } else {
            layer1[p1++] = c;
        }
    }
    layer1[p1++] = '"';
    layer1[p1] = '\0';

    char *out = malloc(p1 * 2u + 1u);
    if (out == NULL) {
        free(layer1);
        return NULL;
    }
    size_t p2 = 0;
    for (size_t i = 0; i < p1; i++) {
        if (layer1[i] == '\\') {
            out[p2++] = '\\';
            out[p2++] = '\\';
        } else if (layer1[i] == '\n' || layer1[i] == '\r' || layer1[i] == '\t') {
            free(out);
            free(layer1);
            return NULL;
        } else {
            out[p2++] = layer1[i];
        }
    }
    out[p2] = '\0';
    free(layer1);
    return out;
}

/* Escape a plain path for a Desktop Entry string value (TryExec): only the
 * backslash needs Desktop Entry string escaping; the path stays unquoted. */
static char *wf_desktop_string_escape(const char *path) {
    if (path == NULL) {
        return NULL;
    }
    size_t len = strlen(path);
    if (len == 0 || len > 65536u) {
        return NULL;
    }
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)path[i];
        if (c < 0x20u || c == 0x7fu) {
            return NULL;
        }
    }
    char *out = malloc(len * 2u + 1u);
    if (out == NULL) {
        return NULL;
    }
    size_t p = 0;
    for (size_t i = 0; i < len; i++) {
        if (path[i] == '\\') {
            out[p++] = '\\';
            out[p++] = '\\';
        } else {
            out[p++] = path[i];
        }
    }
    out[p] = '\0';
    return out;
}

int32_t wf_login_item_set(int32_t on) {
    char *path = wf_autostart_path();
    if (path == NULL) {
        return -1;
    }
    if (on == 0) {
        if (unlink(path) != 0 && errno != ENOENT) {
            free(path);
            return -1;
        }
        free(path);
        return 0;
    }

    char *exe = wf_expected_target_path();
    if (exe == NULL) {
        free(path);
        return -1;
    }
    if (access(exe, X_OK) != 0) {
        free(exe);
        free(path);
        return -1;
    }
    char *quoted = wf_exec_quote(exe);
    char *try_exec = wf_desktop_string_escape(exe);
    free(exe);
    if (quoted == NULL || try_exec == NULL) {
        free(quoted);
        free(try_exec);
        free(path);
        return -1;
    }
    const char *head = "[Desktop Entry]\n"
                       "Version=1.0\n"
                       "Type=Application\n"
                       "Name=Whyfy\n"
                       "Comment=Switches to the strongest saved Wi-Fi network\n"
                       "Exec=";
    const char *middle = "\nTryExec=";
    const char *tail = "\n"
                       "Terminal=false\n"
                       "Hidden=false\n"
                       "X-GNOME-Autostart-enabled=true\n";
    size_t total = strlen(head) + strlen(quoted) + strlen(middle) +
                   strlen(try_exec) + strlen(tail) + 1u;
    char *content = malloc(total);
    if (content == NULL) {
        free(quoted);
        free(try_exec);
        free(path);
        return -1;
    }
    int written = snprintf(content, total, "%s%s%s%s%s", head, quoted, middle,
                           try_exec, tail);
    free(quoted);
    free(try_exec);
    if (written < 0 || (size_t)written >= total) {
        free(content);
        free(path);
        return -1;
    }
    if (wf_mkdir_parents(path, 0755) != 0) {
        free(content);
        free(path);
        return -1;
    }
    size_t plen = strlen(path);
    char *tmp = malloc(plen + 32u);
    if (tmp == NULL) {
        free(content);
        free(path);
        return -1;
    }
    (void)snprintf(tmp, plen + 32u, "%s.tmp.%ld", path, (long)getpid());
    int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0644);
    if (fd < 0) {
        (void)snprintf(tmp, plen + 32u, "%s.tmp.%ld.2", path, (long)getpid());
        fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0644);
    }
    if (fd < 0) {
        free(tmp);
        free(content);
        free(path);
        return -1;
    }
    int ok = wf_write_all(fd, content, (size_t)written) == 0;
    if (ok) {
        (void)fsync(fd);
    }
    if (close(fd) != 0) {
        ok = 0;
    }
    free(content);
    if (!ok || rename(tmp, path) != 0) {
        (void)unlink(tmp);
        free(tmp);
        free(path);
        return -1;
    }
    free(tmp);
    free(path);
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Single instance                                                            */
/* ------------------------------------------------------------------------- */

static int g_instance_fd = -1;

static char *wf_lock_path(int *needs_mkdir) {
    if (needs_mkdir != NULL) {
        *needs_mkdir = 0;
    }
    const char *runtime = getenv("XDG_RUNTIME_DIR");
    if (wf_is_abs(runtime)) {
        return wf_join_path(runtime, "whyfy.lock");
    }
    const char *state = getenv("XDG_STATE_HOME");
    char *base = NULL;
    if (wf_is_abs(state)) {
        base = strdup(state);
    } else {
        const char *home = getenv("HOME");
        if (wf_is_abs(home)) {
            base = wf_join_path(home, ".local/state");
        }
    }
    if (base != NULL) {
        char *dir = wf_join_path(base, "whyfy");
        free(base);
        if (dir == NULL) {
            return NULL;
        }
        char *path = wf_join_path(dir, "single-instance.lock");
        free(dir);
        if (path != NULL && needs_mkdir != NULL) {
            *needs_mkdir = 1;
        }
        return path;
    }
    char buf[64];
    (void)snprintf(buf, sizeof(buf), "/tmp/whyfy-%ld.lock", (long)geteuid());
    return strdup(buf);
}

int32_t wf_single_instance(void) {
    if (g_instance_fd >= 0) {
        return 1;
    }
    int needs_mkdir = 0;
    char *path = wf_lock_path(&needs_mkdir);
    if (path == NULL) {
        return -1;
    }
    if (needs_mkdir && wf_mkdir_parents(path, 0700) != 0) {
        free(path);
        return -1;
    }
    int fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    free(path);
    if (fd < 0) {
        return -1;
    }
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != geteuid()) {
        (void)close(fd);
        return -1;
    }
    (void)fchmod(fd, 0600);
    if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
        int saved = errno;
        (void)close(fd);
        if (saved == EWOULDBLOCK || saved == EAGAIN) {
            return 0;
        }
        return -1;
    }
    g_instance_fd = fd;
    return 1;
}

int32_t wf_process_id(void) {
    pid_t pid = getpid();
    if (pid <= 0) {
        return -1;
    }
    return (int32_t)pid;
}
