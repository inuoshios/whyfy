/* Autostart regression test: two-layer Desktop Entry escaping verified by
 * desktop-file-validate and GLib's GDesktopAppInfo parser, APPIMAGE support,
 * and status reporting for missing/other targets. */
#define _GNU_SOURCE

#include "../../whyfy.h"

#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <gio/gdesktopappinfo.h>
#include <glib.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

static int g_failures = 0;

#define CHECK(cond)                                                                  \
    do {                                                                             \
        if (!(cond)) {                                                               \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
            g_failures++;                                                            \
        }                                                                            \
    } while (0)

static int remove_entry(const char *path, const struct stat *st, int flag, struct FTW *ftw) {
    (void)st;
    (void)flag;
    (void)ftw;
    return remove(path);
}

static void remove_tree(const char *path) {
    if (path != NULL && path[0] != '\0') {
        (void)nftw(path, remove_entry, 16, FTW_DEPTH | FTW_PHYS);
    }
}

static int write_exec_file(const char *path) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0755);
    if (fd < 0) {
        return -1;
    }
    const char text[] = "#!/bin/sh\nexit 0\n";
    ssize_t n = write(fd, text, sizeof(text) - 1u);
    int rc = (n == (ssize_t)(sizeof(text) - 1u)) ? 0 : -1;
    if (close(fd) != 0) {
        rc = -1;
    }
    if (chmod(path, 0755) != 0) {
        rc = -1;
    }
    return rc;
}

static int write_text_file(const char *path, const char *text) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        return -1;
    }
    size_t len = strlen(text);
    ssize_t n = write(fd, text, len);
    int rc = (n == (ssize_t)len) ? 0 : -1;
    if (close(fd) != 0) {
        rc = -1;
    }
    return rc;
}

static char *strip_tryexec_line(const char *content) {
    size_t cap = strlen(content) + 1u;
    char *out = malloc(cap);
    if (out == NULL) {
        return NULL;
    }
    size_t pos = 0;
    const char *p = content;
    while (*p != '\0') {
        const char *nl = strchr(p, '\n');
        size_t len = nl != NULL ? (size_t)(nl - p + 1) : strlen(p);
        if (!(len >= 9u && strncmp(p, "TryExec=", 8u) == 0)) {
            memcpy(out + pos, p, len);
            pos += len;
        }
        p += len;
    }
    out[pos] = '\0';
    return out;
}

static int run_desktop_file_validate(const char *path) {
    pid_t pid = fork();
    if (pid < 0) {
        return -1;
    }
    if (pid == 0) {
        execlp("desktop-file-validate", "desktop-file-validate", path, (char *)NULL);
        _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) {
            return -1;
        }
    }
    if (!WIFEXITED(status)) {
        return -1;
    }
    return WEXITSTATUS(status);
}

static char *read_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        return NULL;
    }
    size_t cap = 4096;
    char *buf = malloc(cap);
    if (buf == NULL) {
        fclose(f);
        return NULL;
    }
    size_t used = 0;
    for (;;) {
        if (used + 1u >= cap) {
            cap *= 2u;
            char *next = realloc(buf, cap);
            if (next == NULL) {
                free(buf);
                fclose(f);
                return NULL;
            }
            buf = next;
        }
        size_t got = fread(buf + used, 1u, cap - used - 1u, f);
        used += got;
        if (got == 0) {
            break;
        }
    }
    fclose(f);
    buf[used] = '\0';
    return buf;
}

int main(void) {
    const char *tmp = getenv("TMPDIR");
    if (tmp == NULL || tmp[0] == '\0') {
        tmp = "/tmp";
    }
    char root[1024];
    snprintf(root, sizeof(root), "%s/whyfy-desktop-test-XXXXXX", tmp);
    if (mkdtemp(root) == NULL) {
        fprintf(stderr, "mkdtemp failed: %s\n", strerror(errno));
        return 1;
    }
    char cfg[1100];
    snprintf(cfg, sizeof(cfg), "%s/config", root);
    setenv("XDG_CONFIG_HOME", cfg, 1);
    unsetenv("HOME");

    char target[1200];
    char other[1200];
    char pct[1200];
    snprintf(target, sizeof(target), "%s/Why fy $HOME `tick` \"q\" \\back.AppImage", root);
    snprintf(other, sizeof(other), "%s/other app", root);
    snprintf(pct, sizeof(pct), "%s/100%% app.AppImage", root);
    CHECK(write_exec_file(other) == 0);
    CHECK(write_exec_file(target) == 0);
    CHECK(write_exec_file(pct) == 0);

    setenv("APPIMAGE", target, 1);
    CHECK(wf_login_item_set(1) == 0);
    CHECK(wf_login_item_status() == WF_LOGIN_ENABLED);

    char desktop[1300];
    snprintf(desktop, sizeof(desktop), "%s/autostart/whyfy.desktop", cfg);
    char *content = read_file(desktop);
    CHECK(content != NULL);
    if (content != NULL) {
        printf("--- generated desktop entry ---\n%s", content);
        free(content);
    }
    int validate_rc = run_desktop_file_validate(desktop);
    CHECK(validate_rc == 0);

    GDesktopAppInfo *info = g_desktop_app_info_new_from_filename(desktop);
    CHECK(info != NULL);
    if (info != NULL) {
        const char *cmdline = g_app_info_get_commandline(G_APP_INFO(info));
        CHECK(cmdline != NULL);
        gchar **argv = NULL;
        gint argc = 0;
        CHECK(cmdline != NULL && g_shell_parse_argv(cmdline, &argc, &argv, NULL));
        CHECK(argc >= 1 && argv != NULL && argv[0] != NULL &&
              strcmp(argv[0], target) == 0);
        if (argc < 1 || argv == NULL || argv[0] == NULL ||
            strcmp(argv[0], target) != 0) {
            fprintf(stderr, "GLib parsed command line: '%s', expected '%s'\n",
                    cmdline != NULL ? cmdline : "(null)", target);
        }
        if (argv != NULL) {
            g_strfreev(argv);
        }
        char *tryexec = g_desktop_app_info_get_string(info, "TryExec");
        CHECK(tryexec != NULL && strcmp(tryexec, target) == 0);
        if (tryexec == NULL || strcmp(tryexec, target) != 0) {
            fprintf(stderr, "GIO TryExec: '%s', expected '%s'\n",
                    tryexec != NULL ? tryexec : "(null)", target);
        }
        g_free(tryexec);
        CHECK(!g_desktop_app_info_get_is_hidden(info));
        g_object_unref(info);
    }

    /* Existing autostart entries without TryExec still work. */
    content = read_file(desktop);
    CHECK(content != NULL);
    if (content != NULL) {
        CHECK(strstr(content, "\nTryExec=") != NULL);
        char *without = strip_tryexec_line(content);
        free(content);
        CHECK(without != NULL);
        if (without != NULL) {
            CHECK(write_text_file(desktop, without) == 0);
            free(without);
            CHECK(wf_login_item_status() == WF_LOGIN_ENABLED);
            CHECK(run_desktop_file_validate(desktop) == 0);
            GDesktopAppInfo *old_info = g_desktop_app_info_new_from_filename(desktop);
            CHECK(old_info != NULL);
            if (old_info != NULL) {
                g_object_unref(old_info);
            }
            /* Regenerate the current entry with TryExec for the rest of the test. */
            CHECK(wf_login_item_set(1) == 0);
            CHECK(wf_login_item_status() == WF_LOGIN_ENABLED);
        }
    }

    /* Another existing target path is not the enabled target. */
    setenv("APPIMAGE", other, 1);
    CHECK(wf_login_item_status() == WF_LOGIN_NOT_REGISTERED);
    setenv("APPIMAGE", target, 1);
    CHECK(wf_login_item_status() == WF_LOGIN_ENABLED);

    /* A literal percent sign is doubled for Desktop Entry field codes. */
    setenv("APPIMAGE", pct, 1);
    CHECK(wf_login_item_set(1) == 0);
    CHECK(wf_login_item_status() == WF_LOGIN_ENABLED);
    CHECK(run_desktop_file_validate(desktop) == 0);
    content = read_file(desktop);
    CHECK(content != NULL);
    if (content != NULL) {
        CHECK(strstr(content, "100%% app.AppImage") != NULL);
        free(content);
    }
    setenv("APPIMAGE", target, 1);
    CHECK(wf_login_item_set(1) == 0);
    CHECK(wf_login_item_status() == WF_LOGIN_ENABLED);

    /* Missing target is not enabled; restoring it makes the entry work again. */
    CHECK(unlink(target) == 0);
    CHECK(wf_login_item_status() == WF_LOGIN_NOT_REGISTERED);
    CHECK(write_exec_file(target) == 0);
    CHECK(wf_login_item_status() == WF_LOGIN_ENABLED);
    CHECK(unlink(target) == 0);
    CHECK(wf_login_item_status() == WF_LOGIN_NOT_REGISTERED);
    CHECK(wf_login_item_set(1) != 0);
    CHECK(wf_login_item_set(0) == 0);
    CHECK(wf_login_item_status() == WF_LOGIN_NOT_REGISTERED);

    unsetenv("APPIMAGE");
    remove_tree(root);
    if (g_failures != 0) {
        fprintf(stderr, "%d test(s) failed\n", g_failures);
        return 1;
    }
    printf("desktop: all tests passed\n");
    return 0;
}
