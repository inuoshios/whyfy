/* Integration tests for the Linux system helpers in sys.c.
 * Built with AddressSanitizer/UndefinedBehaviorSanitizer in CI. */
#define _GNU_SOURCE

#include "../../whyfy.h"

#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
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

static char *read_file(const char *path, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        return NULL;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }
    long size = ftell(f);
    if (size < 0 || size > 4 * 1024 * 1024) {
        fclose(f);
        return NULL;
    }
    rewind(f);
    char *buf = malloc((size_t)size + 1u);
    if (buf == NULL) {
        fclose(f);
        return NULL;
    }
    size_t got = fread(buf, 1u, (size_t)size, f);
    fclose(f);
    buf[got] = '\0';
    if (out_len != NULL) {
        *out_len = got;
    }
    return buf;
}

static int write_text(const char *path, const char *text, mode_t mode) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, mode);
    if (fd < 0) {
        return -1;
    }
    size_t len = strlen(text);
    size_t off = 0;
    while (off < len) {
        ssize_t n = write(fd, text + off, len - off);
        if (n <= 0) {
            close(fd);
            return -1;
        }
        off += (size_t)n;
    }
    return close(fd);
}

static int has_timestamp_prefix(const char *line) {
    /* YYYY-MM-DD HH:MM:SS */
    if (strlen(line) < 19u) {
        return 0;
    }
    for (int i = 0; i < 19; i++) {
        char c = line[i];
        int expect_digit = (i == 0 || i == 1 || i == 2 || i == 3 || i == 5 || i == 6 ||
                            i == 8 || i == 9 || i == 11 || i == 12 || i == 14 || i == 15 ||
                            i == 17 || i == 18);
        if (expect_digit) {
            if (c < '0' || c > '9') {
                return 0;
            }
        } else if (i == 4 || i == 7) {
            if (c != '-') {
                return 0;
            }
        } else if (i == 10) {
            if (c != ' ') {
                return 0;
            }
        } else if (i == 13 || i == 16) {
            if (c != ':') {
                return 0;
            }
        }
    }
    return 1;
}

static void test_process_and_location_settings(void) {
    CHECK(wf_process_id() == (int32_t)getpid());
    CHECK(wf_open_location_settings() == -1);
}

static void test_log_append(const char *root) {
    char path[1024];
    snprintf(path, sizeof(path), "%s/logs/nested/whyfy.log", root);
    const char *line1 = "line one";
    const char *line2 = "connected to caf\xc3\xa9 \xe2\x98\x95";
    wf_log_append((const uint8_t *)path, strlen(path), (const uint8_t *)line1, strlen(line1));
    wf_log_append((const uint8_t *)path, strlen(path), (const uint8_t *)line2, strlen(line2));
    const uint8_t evil[] = {
        'o', 'k', '\n', 'F', 'A', 'K', 'E', '\r', '\t', 0x1b, '[', '3', '1', 'm',
        'r', 'e', 'd', 0x1b, '[', '0', 'm', 0xc2, 0x9b, 'C', '1', 0xe2, 0x80, 0xa8,
        0xff
    };
    wf_log_append((const uint8_t *)path, strlen(path), evil, sizeof(evil));

    size_t len = 0;
    char *content = read_file(path, &len);
    CHECK(content != NULL);
    if (content != NULL) {
        CHECK(has_timestamp_prefix(content));
        const char *nl = strchr(content, '\n');
        CHECK(nl != NULL);
        if (nl != NULL) {
            size_t first_len = (size_t)(nl - content);
            CHECK(first_len == 19u + 1u + strlen(line1));
            CHECK(memcmp(nl - strlen(line1), line1, strlen(line1)) == 0);
            const char *second = nl + 1;
            CHECK(strstr(second, line2) != NULL);
        }
        size_t newlines = 0;
        for (size_t i = 0; i < len; i++) {
            if (content[i] == '\n') {
                newlines++;
            }
        }
        CHECK(newlines == 3u);
        CHECK(strstr(content, "\nFAKE") == NULL);
        CHECK(memchr(content, 0x1bu, len) == NULL);
        CHECK(memchr(content, '\r', len) == NULL);
        const char *c1 = memmem(content, len, "\xc2\x9b", 2u);
        CHECK(c1 == NULL);
        const char *ls = memmem(content, len, "\xe2\x80\xa8", 3u);
        CHECK(ls == NULL);
        CHECK(strstr(content, "ok FAKE") != NULL);
        free(content);
    }

    /* Bad inputs must never crash or create a file. */
    uint8_t with_nul[] = {'/','t','m','p','/','w','f','\0','x'};
    wf_log_append(with_nul, sizeof(with_nul), (const uint8_t *)"x", 1u);
    wf_log_append(NULL, 0u, (const uint8_t *)"x", 1u);
    wf_log_append((const uint8_t *)path, 0u, (const uint8_t *)"x", 1u);
    wf_log_append((const uint8_t *)path, strlen(path), NULL, 0u);
    CHECK(access("/tmp/wf", F_OK) != 0);
}

static void test_login_item(const char *root) {
    char cfg[1024];
    snprintf(cfg, sizeof(cfg), "%s/config", root);
    setenv("XDG_CONFIG_HOME", cfg, 1);
    unsetenv("HOME");

    CHECK(wf_login_item_status() == WF_LOGIN_NOT_REGISTERED);
    CHECK(wf_login_item_set(1) == 0);
    CHECK(wf_login_item_status() == WF_LOGIN_ENABLED);

    char desktop[1200];
    snprintf(desktop, sizeof(desktop), "%s/autostart/whyfy.desktop", cfg);
    char *content = read_file(desktop, NULL);
    CHECK(content != NULL);
    if (content != NULL) {
        CHECK(strstr(content, "[Desktop Entry]") != NULL);
        CHECK(strstr(content, "Type=Application") != NULL);
        CHECK(strstr(content, "Name=Whyfy") != NULL);
        CHECK(strstr(content, "Exec=\"") != NULL);
        CHECK(strstr(content, "Hidden=false") != NULL);
        CHECK(strstr(content, "X-GNOME-Autostart-enabled=true") != NULL);
        free(content);
    }

    CHECK(wf_login_item_set(0) == 0);
    CHECK(wf_login_item_status() == WF_LOGIN_NOT_REGISTERED);
    CHECK(access(desktop, F_OK) != 0);
    /* Disabling twice stays a success. */
    CHECK(wf_login_item_set(0) == 0);

    /* A hidden autostart entry reports not registered. */
    CHECK(wf_login_item_set(1) == 0);
    content = read_file(desktop, NULL);
    CHECK(content != NULL);
    if (content != NULL) {
        char *hidden = strstr(content, "Hidden=false");
        if (hidden != NULL) {
            memcpy(hidden, "Hidden=true ", 12u);
        }
        CHECK(write_text(desktop, content, 0644) == 0);
        free(content);
    }
    CHECK(wf_login_item_status() == WF_LOGIN_NOT_REGISTERED);
    CHECK(wf_login_item_set(0) == 0);

    /* No resolvable base directory: unavailable, not a crash. */
    unsetenv("XDG_CONFIG_HOME");
    CHECK(wf_login_item_status() == WF_LOGIN_UNAVAILABLE);
    CHECK(wf_login_item_set(1) != 0);
}

static int hold_lock_child(int write_fd) {
    int rc = wf_single_instance();
    char byte = rc == 1 ? 'R' : 'E';
    ssize_t ignored = write(write_fd, &byte, 1u);
    (void)ignored;
    close(write_fd);
    if (rc != 1) {
        return 2;
    }
    for (;;) {
        pause();
    }
}

static void test_single_instance(const char *root) {
    char runtime[1024];
    snprintf(runtime, sizeof(runtime), "%s/run", root);
    if (mkdir(runtime, 0700) != 0) {
        CHECK(0);
        return;
    }
    setenv("XDG_RUNTIME_DIR", runtime, 1);

    int pipefd[2];
    CHECK(pipe(pipefd) == 0);
    pid_t child = fork();
    if (child == 0) {
        close(pipefd[0]);
        _exit(hold_lock_child(pipefd[1]));
    }
    close(pipefd[1]);
    char byte = 0;
    ssize_t got = read(pipefd[0], &byte, 1u);
    close(pipefd[0]);
    CHECK(got == 1 && byte == 'R');
    CHECK(child > 0);

    /* The child owns the lock: this process must see another instance. */
    CHECK(wf_single_instance() == 0);

    /* Killing the owner must release the lock even though the file remains. */
    kill(child, SIGKILL);
    int status = 0;
    (void)waitpid(child, &status, 0);

    char lock_path[1200];
    snprintf(lock_path, sizeof(lock_path), "%s/whyfy.lock", runtime);
    CHECK(access(lock_path, F_OK) == 0);

    CHECK(wf_single_instance() == 1);
    CHECK(wf_single_instance() == 1);
}

static void test_open_logs(const char *root) {
    CHECK(wf_open_logs(NULL, 0u) == -1);
    CHECK(wf_open_logs((const uint8_t *)"", 0u) == -1);
    uint8_t with_nul[] = {'/','t','m','p','/','a','\0','b'};
    CHECK(wf_open_logs(with_nul, sizeof(with_nul)) == -1);

    char log_path[1024];
    snprintf(log_path, sizeof(log_path), "%s/open-logs/whyfy.log", root);

    char emptybin[1024];
    snprintf(emptybin, sizeof(emptybin), "%s/emptybin", root);
    (void)mkdir(emptybin, 0755);
    setenv("PATH", emptybin, 1);
    CHECK(wf_open_logs((const uint8_t *)log_path, strlen(log_path)) == -1);
    CHECK(access(log_path, F_OK) == 0);

    char bindir[1024];
    char outp[1024];
    snprintf(bindir, sizeof(bindir), "%s/bin", root);
    snprintf(outp, sizeof(outp), "%s/xdg-arg.txt", root);
    CHECK(mkdir(bindir, 0755) == 0);
    char opener[1200];
    snprintf(opener, sizeof(opener), "%s/xdg-open", bindir);
    const char *script =
        "#!/bin/sh\n"
        "printf '%s' \"$1\" > \"$FAKE_XDG_OUT\"\n";
    CHECK(write_text(opener, script, 0755) == 0);
    setenv("PATH", bindir, 1);
    setenv("FAKE_XDG_OUT", outp, 1);
    CHECK(wf_open_logs((const uint8_t *)log_path, strlen(log_path)) == 0);

    /* The viewer is launched asynchronously in a grandchild. */
    int waited = 0;
    while (access(outp, F_OK) != 0 && waited < 200) {
        struct timespec ts = {0, 20 * 1000 * 1000};
        nanosleep(&ts, NULL);
        waited++;
    }
    size_t len = 0;
    char *seen = read_file(outp, &len);
    CHECK(seen != NULL);
    if (seen != NULL) {
        CHECK(len == strlen(log_path));
        CHECK(strcmp(seen, log_path) == 0);
        free(seen);
    }
}

int main(void) {
    const char *tmp = getenv("TMPDIR");
    if (tmp == NULL || tmp[0] == '\0') {
        tmp = "/tmp";
    }
    char root[1024];
    snprintf(root, sizeof(root), "%s/whyfy-sys-test-XXXXXX", tmp);
    if (mkdtemp(root) == NULL) {
        fprintf(stderr, "mkdtemp failed: %s\n", strerror(errno));
        return 1;
    }

    test_process_and_location_settings();
    test_log_append(root);
    test_login_item(root);
    test_single_instance(root);
    test_open_logs(root);

    remove_tree(root);
    if (g_failures != 0) {
        fprintf(stderr, "%d test(s) failed\n", g_failures);
        return 1;
    }
    printf("sys: all tests passed\n");
    return 0;
}
