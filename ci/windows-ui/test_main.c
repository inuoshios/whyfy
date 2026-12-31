/* Windows CI proof harness for native/windows/ui.c and its renderer.
 * Built with WF_UI_TEST by ci/windows-ui (Windows runner only). */
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef WINVER
#define WINVER 0x0A00
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <oleacc.h>
#include <oleauto.h>
#include <stdarg.h>
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "../whyfy.h"
#include "ui_debug.h"
#include "ui_render.h"

/* ---- Output ---------------------------------------------------------- */

static wchar_t g_out_w[1024];
static char g_out_u8[1024];
static HANDLE g_report = INVALID_HANDLE_VALUE;
static int g_checks;
static int g_failures;

static void out_utf8(const char *text) {
    if (!text) return;
    fputs(text, stdout);
    fflush(stdout);
    if (g_report != INVALID_HANDLE_VALUE) {
        DWORD wrote = 0;
        WriteFile(g_report, text, (DWORD)strlen(text), &wrote, NULL);
    }
}

static void log_line(const char *fmt, ...) {
    char buf[4096];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    out_utf8(buf);
    out_utf8("\n");
}

static int wide_to_utf8(const wchar_t *src, char *dst, int cap) {
    if (cap <= 0) return 0;
    int n = WideCharToMultiByte(CP_UTF8, 0, src, -1, dst, cap, NULL, NULL);
    if (n <= 0) {
        dst[0] = 0;
        return 0;
    }
    return n - 1;
}

static void join_wide(wchar_t *dst, size_t cap, const wchar_t *dir, const wchar_t *name) {
    if (cap == 0) return;
    dst[0] = 0;
    size_t n = wcslen(dir);
    while (n > 0 && (dir[n - 1] == L'\\' || dir[n - 1] == L'/')) n--;
    if (n >= cap) n = cap - 1;
    wcsncpy(dst, dir, n);
    dst[n] = 0;
    if (n + 1 < cap) {
        dst[n++] = L'\\';
        dst[n] = 0;
    }
    wcsncat(dst, name, cap - wcslen(dst) - 1);
}

static void join_out_u8(char *dst, size_t cap, const char *name) {
    snprintf(dst, cap, "%s\\%s", g_out_u8, name);
}

static void check(int cond, const char *fmt, ...) {
    char msg[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    g_checks++;
    if (!cond) g_failures++;
    log_line("%s %s", cond ? "PASS" : "FAIL", msg);
}

/* ---- Fixed UI models ------------------------------------------------- */

static const char JSON_LIVE_GOOD[] =
    "{"
    "\"mode\":\"live\",\"menu_title\":\"\342\210\236 \342\210\22246\","
    "\"chip\":\"Watching\",\"chip_tone\":\"accent\","
    "\"ssid\":\"Home 5G\",\"meta\":\"Sparkly \302\267 WPA2 \302\267 802.11ax\","
    "\"rssi\":\"\342\210\22246\",\"rssi_unit\":\"dBm\",\"mood\":\"good\","
    "\"spark\":[-54,-52,-51,-49,-50,-48,-47,-47,-46,-45,-46,-44,-45,-46,-45,-46],"
    "\"auto_on\":true,\"auto_caption\":\"On \302\267 watching saved networks\","
    "\"nearby_chip\":\"3 in range\","
    "\"rows\":["
    "{\"ssid\":\"Home 5G\",\"sub\":\"Strongest saved network\",\"badge\":\"Connected\",\"rssi\":\"\342\210\22246\",\"rssi_unit\":\"dBm\",\"bars\":4,\"tone\":\"accent\",\"current\":true,\"best\":false},"
    "{\"ssid\":\"Studio\",\"sub\":\"Saved network\",\"badge\":\"\",\"rssi\":\"\342\210\22263\",\"rssi_unit\":\"dBm\",\"bars\":3,\"tone\":\"normal\",\"current\":false,\"best\":false},"
    "{\"ssid\":\"Caf\303\251 Lumen\",\"sub\":\"Saved network\",\"badge\":\"\",\"rssi\":\"\342\210\22274\",\"rssi_unit\":\"dBm\",\"bars\":2,\"tone\":\"weak\",\"current\":false,\"best\":false}"
    "],"
    "\"login_on\":true,\"permission_title\":\"\",\"permission_body\":\"\","
    "\"permission_button\":\"\",\"notice\":\"\""
    "}";

static const char JSON_LIVE_WEAK[] =
    "{"
    "\"mode\":\"live\",\"menu_title\":\"\342\210\236 \342\210\22272\","
    "\"chip\":\"Switching soon\",\"chip_tone\":\"accent\","
    "\"ssid\":\"Caf\303\251 Lumen\",\"meta\":\"Wobbly \302\267 WPA3 \302\267 802.11ac\","
    "\"rssi\":\"\342\210\22272\",\"rssi_unit\":\"dBm\",\"mood\":\"weak\","
    "\"spark\":[-64,-66,-68,-69,-70,-71,-72,-73,-72,-71,-72,-73,-72,-71,-72,-72],"
    "\"auto_on\":true,\"auto_caption\":\"On \302\267 stronger network found\","
    "\"nearby_chip\":\"Studio is stronger\","
    "\"rows\":["
    "{\"ssid\":\"Caf\303\251 Lumen\",\"sub\":\"Connected\",\"badge\":\"Connected\",\"rssi\":\"\342\210\22272\",\"rssi_unit\":\"dBm\",\"bars\":2,\"tone\":\"accent\",\"current\":true,\"best\":false},"
    "{\"ssid\":\"Studio\",\"sub\":\"14 dBm stronger \302\267 checking 1/2\",\"badge\":\"Best\",\"rssi\":\"\342\210\22258\",\"rssi_unit\":\"dBm\",\"bars\":4,\"tone\":\"accent\",\"current\":false,\"best\":true},"
    "{\"ssid\":\"Home 5G\",\"sub\":\"Saved network\",\"badge\":\"\",\"rssi\":\"\342\210\22251\",\"rssi_unit\":\"dBm\",\"bars\":4,\"tone\":\"normal\",\"current\":false,\"best\":false}"
    "],"
    "\"login_on\":false,\"permission_title\":\"\",\"permission_body\":\"\","
    "\"permission_button\":\"\",\"notice\":\"Switching to Studio\342\200\246\""
    "}";

static const char JSON_LIVE_EMPTY[] =
    "{"
    "\"mode\":\"live\",\"menu_title\":\"\342\210\236 \342\210\22258\","
    "\"chip\":\"Paused\",\"chip_tone\":\"muted\","
    "\"ssid\":\"Studio\",\"meta\":\"Cozy \302\267 WPA2 \302\267 802.11ax\","
    "\"rssi\":\"\342\210\22258\",\"rssi_unit\":\"dBm\",\"mood\":\"good\","
    "\"spark\":[-58],"
    "\"auto_on\":false,\"auto_caption\":\"Off \302\267 monitoring only\","
    "\"nearby_chip\":\"No saved networks\","
    "\"rows\":[],"
    "\"login_on\":false,\"permission_title\":\"\",\"permission_body\":\"\","
    "\"permission_button\":\"\",\"notice\":\"\""
    "}";

static const char JSON_LIVE_OFF[] =
    "{"
    "\"mode\":\"live\",\"menu_title\":\"\342\210\236 off\","
    "\"chip\":\"Wi-Fi off\",\"chip_tone\":\"muted\","
    "\"ssid\":\"Wi-Fi is off\",\"meta\":\"Whyfy won\342\200\231t turn it on\","
    "\"rssi\":\"\342\200\224\",\"rssi_unit\":\"\",\"mood\":\"weak\","
    "\"spark\":[],"
    "\"auto_on\":true,\"auto_caption\":\"On \302\267 paused while Wi-Fi is off\","
    "\"nearby_chip\":\"None nearby\","
    "\"rows\":[],"
    "\"login_on\":true,\"permission_title\":\"\",\"permission_body\":\"\","
    "\"permission_button\":\"\",\"notice\":\"\""
    "}";

static const char JSON_LIVE_UNAVAILABLE[] =
    "{"
    "\"mode\":\"live\",\"menu_title\":\"\342\210\236 ?\","
    "\"chip\":\"Wi-Fi unavailable\",\"chip_tone\":\"muted\","
    "\"ssid\":\"Wi-Fi unavailable\",\"meta\":\"No adapter or service\","
    "\"rssi\":\"\342\200\224\",\"rssi_unit\":\"\",\"mood\":\"weak\","
    "\"spark\":[],"
    "\"auto_on\":true,\"auto_caption\":\"On \302\267 paused until Wi-Fi is available\","
    "\"nearby_chip\":\"None nearby\","
    "\"rows\":[],"
    "\"login_on\":true,\"permission_title\":\"\",\"permission_body\":\"\","
    "\"permission_button\":\"\",\"notice\":\"\""
    "}";

static const char JSON_PERMISSION_WAIT[] =
    "{"
    "\"mode\":\"permission\",\"menu_title\":\"\342\210\236 ?\","
    "\"chip\":\"Permission\",\"chip_tone\":\"warn\","
    "\"ssid\":\"\",\"meta\":\"\",\"rssi\":\"\",\"rssi_unit\":\"\",\"mood\":\"weak\","
    "\"spark\":[],"
    "\"auto_on\":false,\"auto_caption\":\"Paused until Location access is allowed\","
    "\"nearby_chip\":\"\",\"rows\":[],\"login_on\":false,"
    "\"permission_title\":\"Location access is needed\","
    "\"permission_body\":\"Allow Whyfy to read Wi-Fi names and signal strengths.\","
    "\"permission_button\":\"Open Location Settings\342\200\246\","
    "\"notice\":\"\""
    "}";

static const char JSON_PERMISSION_DENIED[] =
    "{"
    "\"mode\":\"permission\",\"menu_title\":\"\342\210\236 ?\","
    "\"chip\":\"Needs permission\",\"chip_tone\":\"warn\","
    "\"ssid\":\"\",\"meta\":\"\",\"rssi\":\"\",\"rssi_unit\":\"\",\"mood\":\"weak\","
    "\"spark\":[],"
    "\"auto_on\":false,\"auto_caption\":\"Paused until Location access is allowed\","
    "\"nearby_chip\":\"\",\"rows\":[],\"login_on\":true,"
    "\"permission_title\":\"Location access is off\","
    "\"permission_body\":\"Whyfy isn\342\200\231t allowed to read Wi-Fi names, so it can\342\200\231t tell which saved network has the strongest signal.\","
    "\"permission_button\":\"Open Location Settings\342\200\246\","
    "\"notice\":\"Location access is off\""
    "}";

static const char JSON_LONG_NONLATIN[] =
    "{"
    "\"mode\":\"live\",\"menu_title\":\"\342\210\236 \342\210\22267\","
    "\"chip\":\"Watching\",\"chip_tone\":\"accent\","
    "\"ssid\":\"Biblioth\303\250que \345\233\263\346\233\270\351\244\250 \360\237\232\200 Very Long Network Name That Must Truncate\","
    "\"meta\":\"Wobbly \302\267 WPA2 Enterprise \302\267 802.11ax \302\267 a long meta line that truncates\","
    "\"rssi\":\"\342\210\22267\",\"rssi_unit\":\"dBm\",\"mood\":\"weak\","
    "\"spark\":[-60,-63,-66,-69,-68,-67,-66,-67],"
    "\"auto_on\":true,\"auto_caption\":\"On \302\267 watching saved networks with a caption long enough to truncate\","
    "\"nearby_chip\":\"\320\236\321\207\320\265\320\275\321\214 \320\264\320\273\320\270\320\275\320\275\320\276\320\265 \320\270\320\274\321\217 is stronger\","
    "\"rows\":["
    "{\"ssid\":\"Biblioth\303\250que \345\233\263\346\233\270\351\244\250 \360\237\232\200 Very Long Network Name That Must Truncate\",\"sub\":\"\320\236\321\207\320\265\320\275\321\214 \320\264\320\273\320\270\320\275\320\275\320\276\320\265 \320\276\320\277\320\270\321\201\320\260\320\275\320\270\320\265 \321\201\320\265\321\202\320\270\",\"badge\":\"Connected\",\"rssi\":\"\342\210\22267\",\"rssi_unit\":\"dBm\",\"bars\":2,\"tone\":\"accent\",\"current\":true,\"best\":false},"
    "{\"ssid\":\"\343\202\253\343\203\225\343\202\247\343\203\273\343\203\253\343\203\274\343\203\241\343\203\263 \360\237\214\270\",\"sub\":\"Saved network \302\267 \346\227\245\346\234\254\350\252\236\343\201\256\343\202\265\343\203\226\343\202\277\343\202\244\343\203\210\343\203\253\",\"badge\":\"Best\",\"rssi\":\"\342\210\22255\",\"rssi_unit\":\"dBm\",\"bars\":4,\"tone\":\"accent\",\"current\":false,\"best\":true},"
    "{\"ssid\":\"Caf\303\251 M\303\274nster \360\237\245\250\",\"sub\":\"Saved network\",\"badge\":\"\",\"rssi\":\"\342\210\22273\",\"rssi_unit\":\"dBm\",\"bars\":2,\"tone\":\"weak\",\"current\":false,\"best\":false}"
    "],"
    "\"login_on\":true,\"permission_title\":\"\",\"permission_body\":\"\","
    "\"permission_button\":\"\",\"notice\":\"A very long notice that should truncate with an ellipsis instead of overflowing the pill\""
    "}";

/* Tall scripts: Thai, Devanagari, Tibetan and Arabic with stacked marks and
 * diacritics in the hero, nearby chip and rows. Their ink must stay inside
 * each line's box and never overlap the line below. */
static const char JSON_TALL_SCRIPTS[] =
    "{\"mode\":\"live\",\"menu_title\":\"\342\210\236 \342\210\22262\",\"chip\":\"Watching\",\"chip_tone\":\"accent\",\"ssid\":\"\340\270\243\340\271\211\340\270\262\340\270\231\340\270\201\340\270\262\340\271\201\340\270\237\340\271\203\340\270\201\340\270\245\340\271\211\340\270\232\340\271\211\340\270\262\340\270\231\",\"meta\":\"Cozy \302\267 WPA2 \302\267 802.11ax\",\"rssi\":\"\342\210\22262\",\"rssi_unit\":\"dBm\",\"mood\":\"good\",\"spark\":[-60,-61,-62,-63,-62,-61],\"auto_on\":true,\"auto_caption\":\"On \302\267 watching saved networks\",\"nearby_chip\":\"\340\244\266\340\245\215\340\244\260\340\245\200\340\244\260\340\244\276\340\244\256 \340\244\250\340\245\207\340\244\237\340\244\265\340\244\260\340\245\215\340\244\225 is stronger\",\"rows\":[{\"ssid\":\"\340\270\243\340\271\211\340\270\262\340\270\231\340\270\201\340\270\262\340\271\201\340\270\237\340\271\203\340\270\201\340\270\245\340\271\211\340\270\232\340\271\211\340\270\262\340\270\231\",\"sub\":\"Strongest saved network\",\"badge\":\"Connected\",\"rssi\":\"\342\210\22262\",\"rssi_unit\":\"dBm\",\"bars\":3,\"tone\":\"accent\",\"current\":true,\"best\":false},{\"ssid\":\"\340\244\266\340\245\215\340\244\260\340\245\200\340\244\260\340\244\276\340\244\256 \340\244\256\340\245\213\340\244\254\340\244\276\340\244\207\340\244\262 \340\244\250\340\245\207\340\244\237\340\244\265\340\244\260\340\245\215\340\244\225\",\"sub\":\"Saved network\",\"badge\":\"Best\",\"rssi\":\"\342\210\22255\",\"rssi_unit\":\"dBm\",\"bars\":4,\"tone\":\"accent\",\"current\":false,\"best\":true},{\"ssid\":\"\340\275\226\340\275\274\340\275\221\340\274\213\340\275\200\340\276\261\340\275\262\340\274\213\340\275\221\340\276\262\340\274\213\340\275\242\340\276\222\340\276\261\340\274\213\340\275\226\340\275\274\340\275\221\340\274\213\340\275\241\340\275\262\340\275\202\",\"sub\":\"Saved network\",\"badge\":\"\",\"rssi\":\"\342\210\22271\",\"rssi_unit\":\"dBm\",\"bars\":2,\"tone\":\"normal\",\"current\":false,\"best\":false},{\"ssid\":\"\330\264\331\216\330\250\331\216\331\203\331\216\330\251\331\217 \330\247\331\204\331\204\331\216\331\221\330\247\330\263\331\220\331\204\331\222\331\203\331\220\331\212\331\216\331\221\330\251\331\220 \330\247\331\204\331\222\330\271\331\216\330\261\331\216\330\250\331\220\331\212\331\216\331\221\330\251\",\"sub\":\"Saved network\",\"badge\":\"\",\"rssi\":\"\342\210\22276\",\"rssi_unit\":\"dBm\",\"bars\":1,\"tone\":\"weak\",\"current\":false,\"best\":false}],\"login_on\":false,\"permission_title\":\"\",\"permission_body\":\"\",\"permission_button\":\"\",\"notice\":\"\"}";

typedef struct {
    const char *name;
    const char *json;
} SnapshotState;

static const SnapshotState STATES[] = {
    {"live_good", JSON_LIVE_GOOD},
    {"live_weak", JSON_LIVE_WEAK},
    {"live_empty", JSON_LIVE_EMPTY},
    {"live_off", JSON_LIVE_OFF},
    {"live_unavailable", JSON_LIVE_UNAVAILABLE},
    {"permission_wait", JSON_PERMISSION_WAIT},
    {"permission_denied", JSON_PERMISSION_DENIED},
    {"long_nonlatin", JSON_LONG_NONLATIN},
    {"tall_scripts", JSON_TALL_SCRIPTS},
};

/* ---- Helpers for controls, metrics, console probe -------------------- */

static void send_click(HWND hwnd, int x, int y) {
    LPARAM lp = MAKELPARAM(x, y);
    SendMessageW(hwnd, WM_MOUSEMOVE, 0, lp);
    SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, lp);
    SendMessageW(hwnd, WM_LBUTTONUP, 0, lp);
}

static void rect_center(const RECT *r, int *x, int *y) {
    *x = (r->left + r->right) / 2;
    *y = (r->top + r->bottom) / 2;
}

static void body_rect_from_window(const RECT *win, int dpi, RECT *body) {
    int pad = (int)lroundf(WF_SHADOW_PAD * (float)dpi / 96.0f);
    body->left = win->left + pad;
    body->top = win->top + pad;
    body->right = win->right - pad;
    body->bottom = win->bottom - pad;
}

typedef struct {
    ULONGLONG cpu100ns;
    DWORD handles;
    DWORD gdi;
    DWORD user;
} ProcMetrics;

static void get_metrics(ProcMetrics *m) {
    memset(m, 0, sizeof(*m));
    FILETIME c, e, k, u;
    if (GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u)) {
        ULONGLONG kt = ((ULONGLONG)k.dwHighDateTime << 32) | k.dwLowDateTime;
        ULONGLONG ut = ((ULONGLONG)u.dwHighDateTime << 32) | u.dwLowDateTime;
        m->cpu100ns = kt + ut;
    }
    GetProcessHandleCount(GetCurrentProcess(), &m->handles);
    m->gdi = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    m->user = GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);
}

static void run_update(const char *json) {
    wf_ui_update((const uint8_t *)json, (uint64_t)strlen(json));
}

/* ---- Console attach helper (speaks to a real hidden console) --------- */

/* Full console helper with expected marker argument (argv[4]). */
static int console_helper_full(const wchar_t *whyfy_exe, const wchar_t *arg,
                               const wchar_t *marker, int expected_exit) {
    wchar_t cmd[2048];
    if (wcslen(whyfy_exe) + wcslen(arg) + 8 >= sizeof(cmd) / sizeof(cmd[0])) return 2;
    cmd[0] = L'"';
    wcscpy(cmd + 1, whyfy_exe);
    wcscat(cmd, L"\" ");
    wcscat(cmd, arg);
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput = NULL;
    si.hStdOutput = NULL;
    si.hStdError = NULL;
    memset(&pi, 0, sizeof(pi));
    if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        printf("CONSOLE_LAUNCH_FAIL:%lu", (unsigned long)GetLastError());
        return 1;
    }
    WaitForSingleObject(pi.hProcess, 15000);
    DWORD code = 0xFFFFFFFF;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    int found = 0;
    int total_cells = 0;
    HANDLE conout = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE,
                                FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (conout != INVALID_HANDLE_VALUE) {
        CONSOLE_SCREEN_BUFFER_INFO info;
        memset(&info, 0, sizeof(info));
        if (GetConsoleScreenBufferInfo(conout, &info)) {
            int width = info.dwSize.X;
            int height = info.dwSize.Y;
            if (width > 0 && height > 0 && (long long)width * height < 4000000) {
                total_cells = width * height;
                wchar_t *cells = (wchar_t *)calloc((size_t)total_cells, sizeof(wchar_t));
                if (cells) {
                    DWORD read = 0;
                    COORD origin = {0, 0};
                    if (ReadConsoleOutputCharacterW(conout, cells, (DWORD)total_cells, origin, &read)) {
                        int mlen = (int)wcslen(marker);
                        for (int i = 0; i + mlen <= (int)read; i++) {
                            if (wmemcmp(cells + i, marker, (size_t)mlen) == 0) {
                                found = 1;
                                break;
                            }
                        }
                    }
                    free(cells);
                }
            }
        }
        CloseHandle(conout);
    }
    if (!found) {
        printf("CONSOLE_MISSING");
        return 1;
    }
    if (expected_exit >= 0 && (int)code != expected_exit) {
        printf("CONSOLE_EXIT_%d", (int)code);
        return 1;
    }
    printf("CONSOLE_OK");
    return 0;
}

static int run_console_probe(const wchar_t *self_exe, const wchar_t *whyfy_exe,
                             const wchar_t *arg, const wchar_t *marker, int expected_exit,
                             char *out, size_t out_cap) {
    wchar_t cmd[4096];
    _snwprintf(cmd, sizeof(cmd) / sizeof(cmd[0]) - 1,
               L"\"%ls\" --console-helper \"%ls\" %ls \"%ls\" %d",
               self_exe, whyfy_exe, arg, marker, expected_exit);
    cmd[sizeof(cmd) / sizeof(cmd[0]) - 1] = 0;
    SECURITY_ATTRIBUTES sa;
    memset(&sa, 0, sizeof(sa));
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE rd = NULL, wr = NULL;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return 0;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput = wr;
    si.hStdError = wr;
    memset(&pi, 0, sizeof(pi));
    int launched = CreateProcessW(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    CloseHandle(wr);
    if (!launched) {
        CloseHandle(rd);
        return 0;
    }
    char buf[1024];
    DWORD got = 0, total = 0;
    while (total + 1 < sizeof(buf) && ReadFile(rd, buf + total, (DWORD)(sizeof(buf) - 1 - total), &got, NULL) && got > 0) {
        total += got;
    }
    buf[total] = 0;
    WaitForSingleObject(pi.hProcess, 15000);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(rd);
    if (out && out_cap) {
        strncpy(out, buf, out_cap - 1);
        out[out_cap - 1] = 0;
    }
    return code == 0 && strstr(buf, "CONSOLE_OK") != NULL;
}

/* ---- Tests ----------------------------------------------------------- */

static int test_snapshots(void) {
    int count = 0;
    for (size_t i = 0; i < sizeof(STATES) / sizeof(STATES[0]); i++) {
        for (int dark = 0; dark <= 1; dark++) {
            for (int scale = 1; scale <= 2; scale++) {
                unsigned dpi = scale == 1 ? 96u : 192u;
                char name[128];
                snprintf(name, sizeof(name), "%s_%s_%d00.png", STATES[i].name,
                         dark ? "dark" : "light", scale);
                char path[1200];
                join_out_u8(path, sizeof(path), name);
                int ok = wf_ui_debug_render_png(path, (const uint8_t *)STATES[i].json,
                                                (uint64_t)strlen(STATES[i].json), dpi, dark, 0,
                                                0, 0, 0, 2000.0f);
                int clips = wf_render_debug_clip_violations();
                check(ok && clips == 0, "snapshot %s%s%s", name,
                      clips ? " (glyph clip: " : "", clips ? wf_render_debug_clip_note() : "");
                if (ok && clips == 0) count++;
            }
        }
    }
    /* High contrast, hover/pressed and keyboard focus renders. */
    {
        struct {
            const char *name;
            const char *json;
            unsigned dpi;
            int dark, hc, hover, pressed, focused;
        } extra[] = {
            {"hc_light_live.png", JSON_LIVE_GOOD, 96, 0, 1, 0, 0, 0},
            {"hc_dark_permission.png", JSON_PERMISSION_DENIED, 96, 1, 1, 0, 0, 0},
            {"focus_live_light.png", JSON_LIVE_GOOD, 192, 0, 0, WF_CTRL_SCAN, WF_CTRL_SCAN, WF_CTRL_SCAN},
            {"focus_permission_dark.png", JSON_PERMISSION_WAIT, 192, 1, 0, WF_CTRL_LOCATION, 0, WF_CTRL_LOCATION},
        };
        for (size_t i = 0; i < sizeof(extra) / sizeof(extra[0]); i++) {
            char path[1200];
            join_out_u8(path, sizeof(path), extra[i].name);
            int ok = wf_ui_debug_render_png(path, (const uint8_t *)extra[i].json,
                                            (uint64_t)strlen(extra[i].json), extra[i].dpi,
                                            extra[i].dark, extra[i].hc, extra[i].hover,
                                            extra[i].pressed, extra[i].focused, 2000.0f);
            int clips = wf_render_debug_clip_violations();
            check(ok && clips == 0, "snapshot %s%s%s", extra[i].name,
                  clips ? " (glyph clip: " : "", clips ? wf_render_debug_clip_note() : "");
        }
    }
    return count;
}

static void test_tray_icons(void) {
    struct {
        const char *name;
        int bars;
        int tone;
        int dark;
        int bg;
        int size;
    } icons[] = {
        {"tray_dark_4_good_32.png", 4, 0, 1, 1, 32},
        {"tray_light_4_good_32.png", 4, 0, 0, 2, 32},
        {"tray_dark_2_weak_32.png", 2, 1, 1, 1, 32},
        {"tray_light_2_weak_32.png", 2, 1, 0, 2, 32},
        {"tray_dark_0_none_32.png", 0, 2, 1, 1, 32},
        {"tray_light_0_none_32.png", 0, 2, 0, 2, 32},
        {"tray_dark_4_good_64.png", 4, 0, 1, 1, 64},
        {"tray_light_3_good_64.png", 3, 0, 0, 2, 64},
    };
    for (size_t i = 0; i < sizeof(icons) / sizeof(icons[0]); i++) {
        char path[1200];
        join_out_u8(path, sizeof(path), icons[i].name);
        check(wf_ui_debug_icon_png(path, icons[i].size, icons[i].bars, icons[i].tone,
                                   icons[i].dark, 0, icons[i].bg),
              "tray icon %s", icons[i].name);
    }
}

static void test_tray_and_model(void) {
    WfDebugTrayState st;
    wf_ui_debug_tray_state(&st);
    char tip_utf8[512];
    wide_to_utf8(st.tip, tip_utf8, sizeof(tip_utf8));
    log_line("tray initial: added=%d add_calls=%d remove_calls=%d readds=%d last_error=%d tip='%s'",
             st.added, st.add_calls, st.remove_calls, st.taskbar_readds, st.last_error, tip_utf8);
    check(st.add_calls >= 1, "Shell_NotifyIcon NIM_ADD attempted");
    check(st.added == 1, "notification icon registered in the tray (error %d)", st.last_error);
    check(wcsstr(st.tip, L"\u221E") != NULL, "initial fallback tooltip carries the infinity glyph");

    run_update(JSON_LIVE_GOOD);
    wf_ui_debug_tray_state(&st);
    check(st.bars == 4 && st.tone == 0, "tray icon shows 4 accent bars for -46 dBm (got %d/%d)",
          st.bars, st.tone);
    check(wcsstr(st.tip, L"\u221E \u221246") != NULL, "tooltip carries menu_title signal text");

    run_update(JSON_LIVE_WEAK);
    wf_ui_debug_tray_state(&st);
    check(st.bars == 2 && st.tone == 1, "tray icon shows 2 warm bars for -72 dBm (got %d/%d)",
          st.bars, st.tone);
    check(wcsstr(st.tip, L"\u221272") != NULL, "tooltip follows weak signal title");

    run_update(JSON_PERMISSION_WAIT);
    wf_ui_debug_tray_state(&st);
    check(st.bars == 0 && st.tone == 2, "tray icon shows muted bars while waiting for permission");
    check(wcsstr(st.tip, L"\u221E ?") != NULL, "tooltip follows permission title");

    unsigned tmsg = wf_ui_debug_taskbar_message();
    check(tmsg != 0 && tmsg == RegisterWindowMessageW(L"TaskbarCreated"),
          "TaskbarCreated is the registered window message");
    int before_calls = st.add_calls;
    wf_ui_debug_send_taskbar_created();
    wf_ui_debug_tray_state(&st);
    check(st.add_calls == before_calls + 1 && st.taskbar_readds == 1,
          "TaskbarCreated sent through the window procedure re-adds the tray icon (add_calls %d -> %d)",
          before_calls, st.add_calls);
    check(st.added == 1, "icon registered again after TaskbarCreated (error %d)", st.last_error);
}

static void test_positioning(void) {
    int x, y, w, h;
    RECT work, icon, win, body;
    /* Bottom taskbar. */
    work = (RECT){0, 0, 1920, 1040};
    icon = (RECT){1800, 1044, 1824, 1068};
    wf_ui_debug_position(&work, &icon, 1, 96, 600.0f, &x, &y, &w, &h);
    win = (RECT){x, y, x + w, y + h};
    body_rect_from_window(&win, 96, &body);
    check(w == 404 && h == 648, "100%% popover window is 404x648 (got %dx%d)", w, h);
    check(body.right == 1920 - 8 && body.bottom == 1040 - 8,
          "bottom taskbar: body sits 8px inside work area (right=%ld bottom=%ld)", body.right, body.bottom);
    check(body.left >= 8 && body.top >= 8, "bottom taskbar: body clamped inside work area");

    /* Top taskbar. */
    work = (RECT){0, 40, 1920, 1080};
    icon = (RECT){1800, 8, 1824, 32};
    wf_ui_debug_position(&work, &icon, 1, 96, 600.0f, &x, &y, &w, &h);
    win = (RECT){x, y, x + w, y + h};
    body_rect_from_window(&win, 96, &body);
    check(body.top == 40 + 8, "top taskbar: body sits 8px below work area top (top=%ld)", body.top);
    check(body.bottom <= 1080 - 8 && body.right <= 1920 - 8, "top taskbar: body inside work area");

    /* Left taskbar. */
    work = (RECT){40, 0, 1920, 1080};
    icon = (RECT){8, 500, 32, 524};
    wf_ui_debug_position(&work, &icon, 1, 96, 600.0f, &x, &y, &w, &h);
    win = (RECT){x, y, x + w, y + h};
    body_rect_from_window(&win, 96, &body);
    check(body.left == 40 + 8, "left taskbar: body sits 8px right of work area (left=%ld)", body.left);
    check(body.top >= 8 && body.bottom <= 1080 - 8, "left taskbar: body inside work area");

    /* Right taskbar. */
    work = (RECT){0, 0, 1880, 1080};
    icon = (RECT){1888, 500, 1912, 524};
    wf_ui_debug_position(&work, &icon, 1, 96, 600.0f, &x, &y, &w, &h);
    win = (RECT){x, y, x + w, y + h};
    body_rect_from_window(&win, 96, &body);
    check(body.right == 1880 - 8, "right taskbar: body sits 8px left of work area (right=%ld)", body.right);
    check(body.left >= 8 && body.top >= 8 && body.bottom <= 1080 - 8, "right taskbar: body inside work area");

    /* Secondary monitor offset. */
    work = (RECT){2020, 200, 3300, 920};
    icon = (RECT){3240, 924, 3264, 948};
    wf_ui_debug_position(&work, &icon, 1, 96, 600.0f, &x, &y, &w, &h);
    win = (RECT){x, y, x + w, y + h};
    body_rect_from_window(&win, 96, &body);
    check(body.left >= 2020 + 8 && body.right <= 3300 - 8 &&
          body.top >= 200 + 8 && body.bottom <= 920 - 8,
          "secondary monitor: popover stays inside that monitor's work area");
    check(body.right == 3300 - 8 && body.bottom == 920 - 8,
          "secondary monitor: popover anchors bottom-right near the icon");

    /* 200% DPI. */
    work = (RECT){0, 0, 3840, 2080};
    icon = (RECT){3600, 2088, 3648, 2136};
    wf_ui_debug_position(&work, &icon, 1, 192, 600.0f, &x, &y, &w, &h);
    win = (RECT){x, y, x + w, y + h};
    body_rect_from_window(&win, 192, &body);
    check(w == 808 && h == 1296, "200%% popover window doubles to 808x1296 (got %dx%d)", w, h);
    check(body.right == 3840 - 16 && body.bottom == 2080 - 16,
          "200%% DPI: 16px gap at 200%% (right=%ld bottom=%ld)", body.right, body.bottom);
    check(body.left >= 16 && body.top >= 16, "200%% DPI: body clamped inside work area");
}

static void test_live_placement(void) {
    HWND hwnd = wf_ui_debug_hwnd();
    run_update(JSON_LIVE_GOOD);
    wf_ui_debug_open();
    check(wf_ui_is_open() == 1 && IsWindowVisible(hwnd), "popover open for live placement test");
    NOTIFYICONIDENTIFIER id;
    memset(&id, 0, sizeof(id));
    id.cbSize = sizeof(id);
    id.hWnd = hwnd;
    id.uID = 1;
    RECT icon;
    HRESULT hr = Shell_NotifyIconGetRect(&id, &icon);
    if (SUCCEEDED(hr)) {
        HMONITOR mon = MonitorFromRect(&icon, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi;
        memset(&mi, 0, sizeof(mi));
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(mon, &mi)) {
            UINT dpi = GetDpiForWindow(hwnd);
            if (dpi < 48) dpi = 96;
            int ex = 0, ey = 0, ew = 0, eh = 0;
            wf_ui_debug_position(&mi.rcWork, &icon, 1, dpi, wf_ui_debug_body_height(),
                                 &ex, &ey, &ew, &eh);
            RECT actual;
            GetWindowRect(hwnd, &actual);
            check(abs((int)actual.left - ex) <= 2 && abs((int)actual.top - ey) <= 2 &&
                  abs((int)(actual.right - actual.left) - ew) <= 2 &&
                  abs((int)(actual.bottom - actual.top) - eh) <= 2,
                  "live popover is positioned beside the tray icon (got %ld,%ld %ldx%ld expected %d,%d %dx%d)",
                  actual.left, actual.top, actual.right - actual.left, actual.bottom - actual.top,
                  ex, ey, ew, eh);
        }
    } else {
        log_line("live icon rect unavailable from Shell_NotifyIconGetRect (hr=0x%08lX); pure placement tests cover edges",
                 (unsigned long)hr);
    }
    wf_ui_debug_close();
    check(!IsWindowVisible(hwnd), "popover window is hidden after close");
}

static void test_json_validation(void) {
    run_update(JSON_LIVE_GOOD);
    check(strcmp(wf_ui_debug_model_ssid(), "Home 5G") == 0, "valid live model applied");
    const unsigned char bad_utf8[] = "{\"mode\":\"live\",\"ssid\":\"\377\"}";
    wf_ui_update(bad_utf8, (uint64_t)(sizeof(bad_utf8) - 1));
    check(strcmp(wf_ui_debug_model_ssid(), "Home 5G") == 0, "invalid UTF-8 JSON ignored");
    const char *truncated = "{\"mode\":\"live\",\"ssid\":\"Broken";
    run_update(truncated);
    check(strcmp(wf_ui_debug_model_ssid(), "Home 5G") == 0, "truncated JSON ignored");
    run_update("[1,2,3]");
    check(strcmp(wf_ui_debug_model_ssid(), "Home 5G") == 0, "non-object JSON ignored");
    const char *escaped = "{\"mode\":\"live\",\"ssid\":\"A\\u00e9\\u56f3\\ud83d\\ude80\"}";
    run_update(escaped);
    check(strcmp(wf_ui_debug_model_ssid(), "A\303\251\345\233\263\360\237\232\200") == 0,
          "JSON unicode escapes and surrogate pairs decode to UTF-8");
    const char *nul_escape = "{\"mode\":\"live\",\"ssid\":\"a\\u0000b\"}";
    run_update(nul_escape);
    check(strcmp(wf_ui_debug_model_ssid(), "a b") == 0, "embedded NUL is sanitized to a space");
    const char *wrong_type = "{\"mode\":\"live\",\"ssid\":123}";
    run_update(wrong_type);
    check(strcmp(wf_ui_debug_model_ssid(), "") == 0, "wrong-typed field falls back to default");
    run_update(JSON_LONG_NONLATIN);
    check(strstr(wf_ui_debug_model_ssid(), "\345\233\263\346\233\270\351\244\250") != NULL,
          "long non-Latin SSID kept intact");
    check(wf_ui_debug_body_height() >= 0.0f, "layout hook reachable");
}

static void test_work_area_bounds(void) {
    HWND hwnd = wf_ui_debug_hwnd();
    char big[32768];
    size_t used = 0;
    used += (size_t)snprintf(big + used, sizeof(big) - used,
        "{\"mode\":\"live\",\"menu_title\":\"\342\210\236 \342\210\22246\","
        "\"chip\":\"Watching\",\"chip_tone\":\"accent\",\"ssid\":\"Many rows\","
        "\"meta\":\"Sparkly \302\267 WPA2 \302\267 802.11ax\",\"rssi\":\"\342\210\22246\","
        "\"rssi_unit\":\"dBm\",\"mood\":\"good\",\"spark\":[-46,-45],\"auto_on\":true,"
        "\"auto_caption\":\"On \302\267 watching saved networks\",\"nearby_chip\":\"60 in range\","
        "\"rows\":[");
    for (int i = 0; i < 60 && used + 200 < sizeof(big); i++) {
        used += (size_t)snprintf(big + used, sizeof(big) - used,
            "%s{\"ssid\":\"Saved row %d with a long name that truncates\",\"sub\":\"Saved network\","
            "\"badge\":\"\",\"rssi\":\"\342\210\22260\",\"rssi_unit\":\"dBm\",\"bars\":3,"
            "\"tone\":\"normal\",\"current\":false,\"best\":false}",
            i ? "," : "", i);
    }
    snprintf(big + used, sizeof(big) - used,
        "],\"login_on\":true,\"permission_title\":\"\",\"permission_body\":\"\","
        "\"permission_button\":\"\",\"notice\":\"\"}");

    RECT work = {0, 0, 1280, 900};
    wf_ui_debug_set_work_area(&work, 192);
    float limit = wf_ui_debug_body_height_limit(1280, 900, 192);
    check(limit > 100.0f && limit < 450.0f, "work-area body height limit computed (%.1f DIP)", limit);
    run_update(big);
    wf_ui_debug_open();
    check(wf_ui_is_open() == 1 && IsWindowVisible(hwnd),
          "60-row model still opens under a 900px work area at 200%%");
    check(wf_ui_debug_show_list() == 1 && wf_ui_debug_visible_rows() > 0 &&
          wf_ui_debug_visible_rows() < 60,
          "rows are bounded to what fits the work area (showing %d)", wf_ui_debug_visible_rows());
    check(wf_ui_debug_body_height() <= limit + 0.01f,
          "bounded layout fits work area (%.1f <= %.1f DIP)", wf_ui_debug_body_height(), limit);
    RECT wr;
    GetWindowRect(hwnd, &wr);
    check((wr.bottom - wr.top) <= 8192, "bounded window height stays below 8192px (%ld)",
          (long)(wr.bottom - wr.top));
    char path[1200];
    join_out_u8(path, sizeof(path), "bounded_rows_200.png");
    int shown_rows = wf_ui_debug_visible_rows();
    wf_render_debug_reset_clip();
    int ok = wf_ui_debug_render_png(path, (const uint8_t *)big, (uint64_t)strlen(big), 192, 0, 0,
                                    0, 0, 0, limit);
    check(ok && wf_render_debug_clip_violations() == 0,
          "bounded 60-row snapshot renders%s%s", wf_render_debug_clip_violations() ? ": " : "",
          wf_render_debug_clip_violations() ? wf_render_debug_clip_note() : "");
    char expected_note[64];
    snprintf(expected_note, sizeof(expected_note), "Showing %d of 60", shown_rows);
    check(strcmp(wf_render_debug_list_note(), expected_note) == 0,
          "bounded list says '%s' instead of claiming all 60 rows are shown (got '%s')",
          expected_note, wf_render_debug_list_note());
    wf_ui_debug_close();

    /* Even when no row fits at all, the popover says 0 of 60 are shown. */
    RECT tiny = {0, 0, 1280, 400};
    wf_ui_debug_set_work_area(&tiny, 96);
    float tiny_limit = wf_ui_debug_body_height_limit(1280, 400, 96);
    run_update(big);
    wf_ui_debug_open();
    check(wf_ui_debug_show_list() == 0 && wf_ui_debug_visible_rows() == 0 &&
          wf_ui_debug_body_height() <= tiny_limit + 0.01f,
          "tiny work area hides the list and still fits the body (%.1f <= %.1f DIP)",
          wf_ui_debug_body_height(), tiny_limit);
    join_out_u8(path, sizeof(path), "bounded_rows_hidden_100.png");
    wf_render_debug_reset_clip();
    ok = wf_ui_debug_render_png(path, (const uint8_t *)big, (uint64_t)strlen(big), 96, 0, 0,
                                0, 0, 0, tiny_limit);
    check(strcmp(wf_render_debug_list_note(), "Showing 0 of 60") == 0,
          "hidden list still says 'Showing 0 of 60' (got '%s')", wf_render_debug_list_note());
    check(ok && wf_render_debug_clip_violations() == 0,
          "hidden-list snapshot renders with the truncation note%s%s",
          wf_render_debug_clip_violations() ? ": " : "",
          wf_render_debug_clip_violations() ? wf_render_debug_clip_note() : "");
    wf_ui_debug_close();
    wf_ui_debug_set_work_area(NULL, 0);
    run_update(JSON_LIVE_GOOD);
    join_out_u8(path, sizeof(path), "bounded_rows_untruncated_100.png");
    wf_render_debug_reset_clip();
    ok = wf_ui_debug_render_png(path, (const uint8_t *)JSON_LIVE_GOOD,
                                (uint64_t)strlen(JSON_LIVE_GOOD), 96, 0, 0, 0, 0, 0, 2000.0f);
    check(ok && wf_render_debug_list_note()[0] == '\0',
          "untruncated list keeps the model chip and adds no truncation note (got '%s')",
          wf_render_debug_list_note());
    wf_ui_debug_set_work_area(&work, 192);
    run_update(JSON_LIVE_GOOD);

    char perm[8192];
    size_t pu = (size_t)snprintf(perm, sizeof(perm),
        "{\"mode\":\"permission\",\"menu_title\":\"\342\210\236 ?\",\"chip\":\"Permission\","
        "\"chip_tone\":\"warn\",\"permission_title\":\"Location access is needed\","
        "\"permission_body\":\"");
    for (int i = 0; i < 250 && pu + 30 < sizeof(perm); i++) {
        pu += (size_t)snprintf(perm + pu, sizeof(perm) - pu, "word%d ", i);
    }
    snprintf(perm + pu, sizeof(perm) - pu,
        "\",\"permission_button\":\"Open Location Settings\342\200\246\","
        "\"login_on\":true,\"auto_on\":false,\"spark\":[],\"rows\":[],\"notice\":\"\"}");
    run_update(perm);
    wf_ui_debug_open();
    check(wf_ui_is_open() == 1 && IsWindowVisible(hwnd), "huge permission paragraph still opens");
    check(wf_ui_debug_body_height() <= limit + 0.01f,
          "permission view text is bounded to work area (%.1f <= %.1f DIP)",
          wf_ui_debug_body_height(), limit);
    join_out_u8(path, sizeof(path), "bounded_permission_200.png");
    wf_render_debug_reset_clip();
    ok = wf_ui_debug_render_png(path, (const uint8_t *)perm, (uint64_t)strlen(perm), 192, 0, 0,
                                0, 0, 0, limit);
    check(ok && wf_render_debug_clip_violations() == 0,
          "bounded huge-permission snapshot renders%s%s", wf_render_debug_clip_violations() ? ": " : "",
          wf_render_debug_clip_violations() ? wf_render_debug_clip_note() : "");
    wf_ui_debug_close();
    wf_ui_debug_set_work_area(NULL, 0);
    run_update(JSON_LIVE_GOOD);
}

static void test_window_lifecycle(void) {
    run_update(JSON_LIVE_GOOD);
    wf_ui_debug_open();
    HWND hwnd = wf_ui_debug_hwnd();
    check(wf_ui_is_open() == 1 && IsWindow(hwnd), "window lifecycle: popover open");
    LRESULT closed = SendMessageW(hwnd, WM_CLOSE, 0, 0);
    check(closed == 0 && wf_ui_is_open() == 0 && IsWindow(hwnd) && !IsWindowVisible(hwnd),
          "WM_CLOSE hides the popover and keeps the window alive");
    wf_ui_debug_tray_click(NIN_SELECT);
    check(wf_ui_is_open() == 1, "tray can reopen after WM_CLOSE");

    SendMessageW(hwnd, WM_SYSCOMMAND, SC_CLOSE, 0);
    check(wf_ui_is_open() == 0 && IsWindow(hwnd) && !IsWindowVisible(hwnd),
          "SC_CLOSE (Alt+F4) hides the popover instead of destroying it");
    wf_ui_debug_tray_click(NIN_SELECT);
    check(wf_ui_is_open() == 1, "tray can reopen after Alt+F4");

    LRESULT queried = SendMessageW(hwnd, WM_QUERYENDSESSION, 0, 0);
    check(queried == TRUE && wf_ui_is_open() == 0 && IsWindow(hwnd),
          "WM_QUERYENDSESSION hides the popover and allows logoff");
    SendMessageW(hwnd, WM_ENDSESSION, 0, 0);
    WfDebugTrayState st;
    wf_ui_debug_tray_state(&st);
    check(st.added == 1, "WM_ENDSESSION(FALSE) leaves the tray icon alone");
    wf_ui_debug_open();
    SendMessageW(hwnd, WM_QUERYENDSESSION, 0, 0);
    SendMessageW(hwnd, WM_ENDSESSION, TRUE, 0);
    wf_ui_debug_tray_state(&st);
    check(st.added == 0 && IsWindow(hwnd), "WM_ENDSESSION(TRUE) removes the tray icon cleanly");
    int removes_after_logoff = st.remove_calls;
    SendMessageW(hwnd, WM_ENDSESSION, TRUE, 0);
    wf_ui_debug_tray_state(&st);
    check(st.remove_calls == removes_after_logoff,
          "icon removals are counted only when Shell_NotifyIcon succeeds");
    wf_ui_debug_send_taskbar_created();
    wf_ui_debug_tray_state(&st);
    check(st.added == 1, "tray icon restored after logoff test");

    wf_ui_debug_open();
    HWND old_hwnd = wf_ui_debug_hwnd();
    wf_ui_debug_destroy_window();
    HWND new_hwnd = wf_ui_debug_hwnd();
    wf_ui_debug_tray_state(&st);
    check(new_hwnd != NULL && new_hwnd != old_hwnd && !IsWindow(old_hwnd),
          "unexpected WM_DESTROY recreates the popover window");
    check(wf_ui_is_open() == 0 && st.added == 1,
          "unexpected WM_DESTROY restores the tray icon on the new window");
    wf_ui_debug_tray_click(NIN_SELECT);
    check(wf_ui_is_open() == 1 && IsWindowVisible(new_hwnd),
          "tray opens the recreated popover window");
    RECT scanR;
    check(wf_ui_debug_control_rect_px(WF_CTRL_SCAN, &scanR), "controls exist on recreated window");
    int sx, sy;
    rect_center(&scanR, &sx, &sy);
    wf_ui_take_clicks();
    send_click(new_hwnd, sx, sy);
    check(wf_ui_take_clicks() == WF_CLICK_SCAN, "recreated window still handles clicks");
    wf_ui_debug_close();
}

static void test_numeric_bounds(void) {
    HWND hwnd = wf_ui_debug_hwnd();
    (void)hwnd;
    const char *json =
        "{\"mode\":\"live\",\"ssid\":\"Bounds\",\"spark\":[1e308,-1e308,1e300,-1e300,0,12.5],"
        "\"rows\":["
        "{\"ssid\":\"a\",\"bars\":3},"
        "{\"ssid\":\"b\",\"bars\":4294967297},"
        "{\"ssid\":\"c\",\"bars\":-7},"
        "{\"ssid\":\"d\",\"bars\":999999999999999999999999999999},"
        "{\"ssid\":\"e\",\"bars\":2.5},"
        "{\"ssid\":\"f\",\"bars\":2.0},"
        "{\"ssid\":\"g\",\"bars\":\"3\"},"
        "{\"ssid\":\"h\",\"bars\":1e2},"
        "{\"ssid\":\"i\",\"bars\":4},"
        "{\"ssid\":\"j\",\"bars\":0}"
        "]}";
    run_update(json);
    check(strcmp(wf_ui_debug_model_ssid(), "Bounds") == 0, "numeric-bounds model accepted");
    int expected_bars[] = {3, 4, 0, 4, 0, 0, 0, 0, 4, 0};
    int bars_ok = 1;
    for (int i = 0; i < 10; i++) {
        if (wf_ui_debug_row_bars(i) != expected_bars[i]) bars_ok = 0;
    }
    check(bars_ok, "bars accepts only integers and clamps to 0..4");
    check(wf_ui_debug_spark_count() == 6, "six finite spark values kept");
    int spark_ok = wf_ui_debug_spark_count() == 6;
    for (int i = 0; i < wf_ui_debug_spark_count(); i++) {
        double v = wf_ui_debug_spark_value(i);
        if (!isfinite(v) || v < -1000000.0 || v > 1000000.0) spark_ok = 0;
    }
    check(spark_ok, "spark values are finite and bounded to [-1e6, 1e6]");
    check(wf_ui_debug_spark_value(0) == 1000000.0 && wf_ui_debug_spark_value(1) == -1000000.0 &&
          wf_ui_debug_spark_value(5) == 12.5, "extreme spark values clamp to the bound");

    char path[1200];
    join_out_u8(path, sizeof(path), "spark_extreme_light_100.png");
    wf_render_debug_reset_clip();
    int ok = wf_ui_debug_render_png(path, (const uint8_t *)json, (uint64_t)strlen(json), 96, 0, 0,
                                    0, 0, 0, 2000.0f);
    int clips = wf_render_debug_clip_violations();
    check(ok && clips == 0, "extreme finite spark renders without overflow%s%s", clips ? ": " : "",
          clips ? wf_render_debug_clip_note() : "");

    run_update(JSON_LIVE_GOOD);
    const char *overflow_json = "{\"mode\":\"live\",\"ssid\":\"Inf\",\"spark\":[1e999]}";
    run_update(overflow_json);
    check(strcmp(wf_ui_debug_model_ssid(), "Home 5G") == 0,
          "non-finite JSON number rejects the update instead of reaching the renderer");
}

static void reopen_live(HWND hwnd) {
    (void)hwnd;
    if (!wf_ui_is_open()) wf_ui_debug_open();
}

static void test_mouse_controls(void) {
    HWND hwnd = wf_ui_debug_hwnd();
    run_update(JSON_LIVE_GOOD);
    wf_ui_take_clicks();
    wf_ui_debug_open();
    check(wf_ui_is_open() == 1, "popover opens from debug open");
    check(IsWindowVisible(wf_ui_debug_hwnd()) != 0, "popover window is visible while open");

    struct {
        WfControl ctrl;
        uint32_t bit;
        int stays_open;
        const char *name;
    } controls[] = {
        {WF_CTRL_SCAN, WF_CLICK_SCAN, 1, "Scan now"},
        {WF_CTRL_RECONNECT, WF_CLICK_RECONNECT, 1, "Reconnect"},
        {WF_CTRL_AUTO, WF_CLICK_AUTO, 1, "Auto switch"},
        {WF_CTRL_LOGIN, WF_CLICK_LOGIN, 1, "Start at login"},
        {WF_CTRL_LOGS, WF_CLICK_LOGS, 0, "Logs"},
        {WF_CTRL_QUIT, WF_CLICK_QUIT, 0, "Quit"},
    };
    for (size_t i = 0; i < sizeof(controls) / sizeof(controls[0]); i++) {
        reopen_live(hwnd);
        wf_ui_take_clicks();
        RECT r;
        check(wf_ui_debug_control_rect_px(controls[i].ctrl, &r), "%s has a control rect", controls[i].name);
        int cx, cy;
        rect_center(&r, &cx, &cy);
        send_click(hwnd, cx, cy);
        uint32_t got = wf_ui_take_clicks();
        check(got == controls[i].bit, "mouse click %s sets click bit 0x%X (got 0x%X)",
              controls[i].name, controls[i].bit, got);
        check((wf_ui_is_open() != 0) == (controls[i].stays_open != 0),
              "mouse click %s %s the popover", controls[i].name,
              controls[i].stays_open ? "keeps" : "closes");
        if (controls[i].ctrl == WF_CTRL_QUIT) {
            WfDebugTrayState st;
            wf_ui_debug_tray_state(&st);
            check(st.remove_calls >= 1, "Quit removes the notification icon");
        }
    }

    /* Permission view: location button works, the muted Auto card does not. */
    run_update(JSON_PERMISSION_WAIT);
    wf_ui_take_clicks();
    wf_ui_debug_open();
    RECT autoR;
    check(wf_ui_debug_auto_rect_px(&autoR), "permission auto card has area");
    int ax, ay;
    rect_center(&autoR, &ax, &ay);
    send_click(hwnd, ax, ay);
    check(wf_ui_take_clicks() == 0, "muted Auto card in permission view emits no click");
    check(wf_ui_is_open() == 1, "muted Auto card click keeps permission popover open");
    RECT locR;
    check(wf_ui_debug_control_rect_px(WF_CTRL_LOCATION, &locR), "location button has rect");
    int lx, ly;
    rect_center(&locR, &lx, &ly);
    send_click(hwnd, lx, ly);
    check(wf_ui_take_clicks() == WF_CLICK_LOCATION_SETTINGS,
          "mouse click Open Location Settings sets its click bit");
    check(wf_ui_is_open() == 0, "Open Location Settings closes the popover");
    RECT logsR;
    wf_ui_debug_open();
    check(wf_ui_debug_control_rect_px(WF_CTRL_LOGS, &logsR), "logs control exists in permission view");
    int lgx, lgy;
    rect_center(&logsR, &lgx, &lgy);
    send_click(hwnd, lgx, lgy);
    check(wf_ui_take_clicks() == WF_CLICK_LOGS, "logs works in permission view");
    wf_ui_debug_send_taskbar_created();

    /* Hover and focus-loss / Escape / tray toggle behavior. */
    run_update(JSON_LIVE_GOOD);
    wf_ui_debug_open();
    RECT scanR;
    wf_ui_debug_control_rect_px(WF_CTRL_SCAN, &scanR);
    int sx, sy;
    rect_center(&scanR, &sx, &sy);
    SendMessageW(hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(sx, sy));
    check(wf_ui_debug_hover() == WF_CTRL_SCAN, "mouse move sets hover on Scan now");
    check(wf_ui_debug_control_at_px(sx, sy) == WF_CTRL_SCAN, "hit test resolves Scan now");
    SendMessageW(hwnd, WM_MOUSELEAVE, 0, 0);
    check(wf_ui_debug_hover() == WF_CTRL_NONE, "mouse leave clears hover");

    SendMessageW(hwnd, WM_ACTIVATE, MAKEWPARAM(WA_INACTIVE, 0), 0);
    check(wf_ui_is_open() == 0, "focus loss closes the popover");
    wf_ui_debug_tray_click(NIN_SELECT);
    check(wf_ui_is_open() == 0, "tray click right after focus loss does not immediately reopen");
    Sleep(450);
    wf_ui_debug_tray_click(NIN_SELECT);
    check(wf_ui_is_open() == 1, "tray click opens the popover");
    wf_ui_debug_tray_click(NIN_SELECT);
    check(wf_ui_is_open() == 0, "second tray click closes the popover");

    wf_ui_debug_open();
    SendMessageW(hwnd, WM_KEYDOWN, VK_ESCAPE, 0);
    check(wf_ui_is_open() == 0, "Escape closes the popover");
}

static void test_context_click(void) {
    HWND hwnd = wf_ui_debug_hwnd();
    run_update(JSON_LIVE_GOOD);
    wf_ui_debug_open();
    check(wf_ui_is_open() == 1, "context-click test opens popover");
    wf_ui_debug_tray_click(WM_CONTEXTMENU);
    check(wf_ui_is_open() == 0, "right-click closes an open popover");
    wf_ui_debug_open();
    SendMessageW(hwnd, WM_ACTIVATE, MAKEWPARAM(WA_INACTIVE, 0), 0);
    check(wf_ui_is_open() == 0, "focus loss closes popover before right-click");
    wf_ui_debug_tray_click(WM_CONTEXTMENU);
    check(wf_ui_is_open() == 0,
          "right-click right after focus loss does not close and reopen the popover");
    Sleep(450);
    wf_ui_debug_tray_click(WM_CONTEXTMENU);
    check(wf_ui_is_open() == 1, "right-click opens the popover after the guard window");
    wf_ui_debug_tray_click(WM_CONTEXTMENU);
    check(wf_ui_is_open() == 0, "right-click toggles the popover closed");
}

static void test_keyboard(void) {
    HWND hwnd = wf_ui_debug_hwnd();
    run_update(JSON_LIVE_GOOD);
    wf_ui_take_clicks();
    wf_ui_debug_open();
    SendMessageW(hwnd, WM_KEYDOWN, VK_TAB, 0);
    check(wf_ui_debug_focused() == WF_CTRL_SCAN, "Tab focuses Scan now");
    SendMessageW(hwnd, WM_KEYDOWN, VK_TAB, 0);
    check(wf_ui_debug_focused() == WF_CTRL_RECONNECT, "Tab 2 focuses Reconnect");
    SendMessageW(hwnd, WM_KEYDOWN, VK_TAB, 0);
    check(wf_ui_debug_focused() == WF_CTRL_AUTO, "Tab 3 focuses Auto switch");
    SendMessageW(hwnd, WM_KEYDOWN, VK_TAB, 0);
    check(wf_ui_debug_focused() == WF_CTRL_LOGIN, "Tab 4 focuses Start at login");
    SendMessageW(hwnd, WM_KEYDOWN, VK_TAB, 0);
    SendMessageW(hwnd, WM_KEYDOWN, VK_TAB, 0);
    check(wf_ui_debug_focused() == WF_CTRL_QUIT, "Tab 6 focuses Quit");
    SendMessageW(hwnd, WM_KEYDOWN, VK_TAB, 0);
    check(wf_ui_debug_focused() == WF_CTRL_SCAN, "Tab wraps to Scan now");
    SendMessageW(hwnd, WM_KEYDOWN, VK_UP, 0);
    check(wf_ui_debug_focused() == WF_CTRL_QUIT, "Up arrow wraps backward to Quit");
    SendMessageW(hwnd, WM_KEYDOWN, VK_HOME, 0);
    check(wf_ui_debug_focused() == WF_CTRL_SCAN, "Home focuses first control");
    SendMessageW(hwnd, WM_KEYDOWN, VK_END, 0);
    check(wf_ui_debug_focused() == WF_CTRL_QUIT, "End focuses last control");
    SendMessageW(hwnd, WM_KEYDOWN, VK_HOME, 0);
    SendMessageW(hwnd, WM_KEYDOWN, VK_RETURN, 0);
    check(wf_ui_take_clicks() == WF_CLICK_SCAN, "Enter activates focused Scan now");
    SendMessageW(hwnd, WM_KEYDOWN, VK_SPACE, 0);
    check(wf_ui_take_clicks() == WF_CLICK_SCAN, "Space activates focused Scan now");
    SendMessageW(hwnd, WM_KEYDOWN, VK_ESCAPE, 0);
    check(wf_ui_is_open() == 0, "Escape after keyboard focus closes popover");

    /* Focus order in permission view includes location and skips the muted auto card. */
    run_update(JSON_PERMISSION_WAIT);
    wf_ui_debug_open();
    SendMessageW(hwnd, WM_KEYDOWN, VK_TAB, 0);
    check(wf_ui_debug_focused() == WF_CTRL_LOCATION, "permission Tab starts at location button");
    SendMessageW(hwnd, WM_KEYDOWN, VK_TAB, 0);
    check(wf_ui_debug_focused() == WF_CTRL_LOGIN, "permission focus order reaches Start at login");
    SendMessageW(hwnd, WM_KEYDOWN, VK_RETURN, 0);
    check(wf_ui_take_clicks() == WF_CLICK_LOGIN, "keyboard login toggle emits click bit");
    SendMessageW(hwnd, WM_KEYDOWN, VK_ESCAPE, 0);
}

static void test_accessibility(void) {
    HWND hwnd = wf_ui_debug_hwnd();
    static const GUID IID_acc_local =
        {0x618736E0, 0x3C3D, 0x11CF, {0x81, 0x0C, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};
    run_update(JSON_LIVE_GOOD);
    wf_ui_take_clicks();
    wf_ui_debug_open();
    IAccessible *acc = NULL;
    HRESULT hr = AccessibleObjectFromWindow(hwnd, OBJID_CLIENT, &IID_acc_local, (void **)&acc);
    check(SUCCEEDED(hr) && acc != NULL, "AccessibleObjectFromWindow returns IAccessible");
    if (!acc) return;
    VARIANT self;
    self.vt = VT_I4;
    self.lVal = CHILDID_SELF;
    BSTR rootName = NULL;
    acc->lpVtbl->get_accName(acc, self, &rootName);
    check(rootName && wcscmp(rootName, L"Whyfy") == 0, "accessible root name is Whyfy");
    if (rootName) SysFreeString(rootName);
    long count = 0;
    acc->lpVtbl->get_accChildCount(acc, &count);
    check(count == 6, "live view exposes 6 accessible controls (got %ld)", count);
    const wchar_t *expected[6] = {L"Scan now", L"Reconnect", L"Auto switch", L"Start at login", L"Open logs", L"Quit"};
    int names_ok = 1;
    for (int i = 0; i < 6 && i < count; i++) {
        VARIANT ch;
        ch.vt = VT_I4;
        ch.lVal = i + 1;
        BSTR name = NULL;
        acc->lpVtbl->get_accName(acc, ch, &name);
        if (!name || wcscmp(name, expected[i]) != 0) names_ok = 0;
        if (name) SysFreeString(name);
    }
    check(names_ok, "accessible child names match visible controls");
    VARIANT ch2;
    ch2.vt = VT_I4;
    ch2.lVal = 3;
    VARIANT role;
    acc->lpVtbl->get_accRole(acc, ch2, &role);
    VARIANT state;
    acc->lpVtbl->get_accState(acc, ch2, &state);
    check(role.vt == VT_I4 && role.lVal == ROLE_SYSTEM_CHECKBUTTON, "Auto switch role is check button");
    check(state.vt == VT_I4 && (state.lVal & STATE_SYSTEM_CHECKED) != 0,
          "Auto switch exposes checked state");
    BSTR action = NULL;
    acc->lpVtbl->get_accDefaultAction(acc, ch2, &action);
    check(action && wcscmp(action, L"Toggle") == 0, "Auto switch default action is Toggle");
    if (action) SysFreeString(action);

    VARIANT ch1;
    ch1.vt = VT_I4;
    ch1.lVal = 1;
    acc->lpVtbl->accSelect(acc, SELFLAG_TAKEFOCUS, ch1);
    check(wf_ui_debug_focused() == WF_CTRL_SCAN, "accSelect focus moves to Scan now");
    long l = 0, t = 0, w = 0, h = 0;
    acc->lpVtbl->accLocation(acc, &l, &t, &w, &h, ch1);
    check(w > 0 && h > 0, "accLocation returns Scan now bounds (%ld,%ld %ldx%ld)", l, t, w, h);
    RECT quitR;
    wf_ui_debug_control_rect_px(WF_CTRL_QUIT, &quitR);
    int qx, qy;
    rect_center(&quitR, &qx, &qy);
    POINT qpt = {qx, qy};
    ClientToScreen(hwnd, &qpt);
    VARIANT hit;
    acc->lpVtbl->accHitTest(acc, qpt.x, qpt.y, &hit);
    check(hit.vt == VT_I4 && hit.lVal == 6, "accHitTest finds Quit as child 6");
    acc->lpVtbl->accDoDefaultAction(acc, ch1);
    check(wf_ui_take_clicks() == WF_CLICK_SCAN, "accDoDefaultAction on Scan now emits click bit");

    run_update(JSON_PERMISSION_WAIT);
    if (!wf_ui_is_open()) wf_ui_debug_open();
    acc->lpVtbl->get_accChildCount(acc, &count);
    check(count == 4, "permission view exposes 4 accessible controls (got %ld)", count);
    ch1.lVal = 1;
    BSTR locName = NULL;
    acc->lpVtbl->get_accName(acc, ch1, &locName);
    check(locName && wcsstr(locName, L"Open Location Settings") != NULL,
          "permission first control name carries the location button label");
    if (locName) SysFreeString(locName);
    acc->lpVtbl->accDoDefaultAction(acc, ch1);
    check(wf_ui_take_clicks() == WF_CLICK_LOCATION_SETTINGS,
          "accessible default action on location emits its click bit");
    check(wf_ui_is_open() == 0, "accessible location action closes the popover");
    acc->lpVtbl->Release(acc);
}

static void test_performance_and_handles(void) {
    ProcMetrics before, after;
    char json[1536];
    /* Warm up COM/D2D/DirectWrite/icon paths. */
    run_update(JSON_LIVE_GOOD);
    for (int i = 0; i < 20; i++) {
        run_update(JSON_LIVE_GOOD);
        wf_ui_debug_open();
        wf_ui_debug_close();
    }
    wf_ui_take_clicks();

    /* Hidden model updates: closed popover stays cheap. */
    run_update(JSON_LIVE_GOOD);
    wf_ui_debug_close();
    get_metrics(&before);
    for (int i = 0; i < 500; i++) run_update(JSON_LIVE_GOOD);
    get_metrics(&after);
    double cpu_ms = (double)(after.cpu100ns - before.cpu100ns) / 10000.0;
    log_line("metrics hidden_updates=500 cpu_ms=%.1f handles=%ld gdi=%ld user=%ld", cpu_ms,
             (long)(after.handles - before.handles), (long)(after.gdi - before.gdi),
             (long)(after.user - before.user));
    check(cpu_ms < 500.0, "500 hidden updates stay cheap (%.1f ms CPU)", cpu_ms);
    check(after.handles <= before.handles + 4, "hidden updates do not leak handles (+%ld)",
          (long)(after.handles - before.handles));
    check(after.gdi <= before.gdi + 4 && after.user <= before.user + 4,
          "hidden updates do not leak GDI/USER objects (+%ld/+%ld)",
          (long)(after.gdi - before.gdi), (long)(after.user - before.user));

    /* Varying updates that rewrite strings and tooltips. */
    get_metrics(&before);
    for (int i = 0; i < 300; i++) {
        snprintf(json, sizeof(json),
                 "{\"mode\":\"live\",\"menu_title\":\"\342\210\236 \342\210\22246\","
                 "\"chip\":\"Watching\",\"chip_tone\":\"accent\",\"ssid\":\"Home %d\","
                 "\"meta\":\"Sparkly \302\267 WPA2 \302\267 802.11ax\",\"rssi\":\"\342\210\22246\","
                 "\"rssi_unit\":\"dBm\",\"mood\":\"good\",\"spark\":[-46,-45],\"auto_on\":true,"
                 "\"auto_caption\":\"On \302\267 watching saved networks\",\"nearby_chip\":\"1 in range\","
                 "\"rows\":[],\"login_on\":true,\"notice\":\"\"}", i);
        run_update(json);
    }
    get_metrics(&after);
    log_line("metrics varying_updates=300 handles=%ld gdi=%ld user=%ld",
             (long)(after.handles - before.handles), (long)(after.gdi - before.gdi),
             (long)(after.user - before.user));
    check(after.handles <= before.handles + 6, "varying hidden updates do not leak handles (+%ld)",
          (long)(after.handles - before.handles));
    check(after.gdi <= before.gdi + 6 && after.user <= before.user + 6,
          "varying hidden updates do not leak GDI/USER objects (+%ld/+%ld)",
          (long)(after.gdi - before.gdi), (long)(after.user - before.user));

    /* Icon regeneration path (signal changes) does not leak icons/handles. */
    get_metrics(&before);
    for (int i = 0; i < 60; i++) {
        const char *src = (i % 3 == 0) ? JSON_LIVE_GOOD
                         : (i % 3 == 1) ? JSON_LIVE_WEAK
                                        : JSON_PERMISSION_WAIT;
        run_update(src);
    }
    get_metrics(&after);
    log_line("metrics icon_state_updates=60 handles=%ld gdi=%ld user=%ld",
             (long)(after.handles - before.handles), (long)(after.gdi - before.gdi),
             (long)(after.user - before.user));
    check(after.gdi <= before.gdi + 6, "tray icon updates do not leak GDI objects (+%ld)",
          (long)(after.gdi - before.gdi));
    check(after.handles <= before.handles + 6, "tray icon updates do not leak handles (+%ld)",
          (long)(after.handles - before.handles));

    /* Idle pump while hidden and while open. */
    wf_ui_debug_close();
    run_update(JSON_LIVE_GOOD);
    get_metrics(&before);
    wf_ui_pump(0.5);
    wf_ui_pump(0.5);
    get_metrics(&after);
    double idle_hidden_ms = (double)(after.cpu100ns - before.cpu100ns) / 10000.0;
    log_line("metrics idle_hidden_1s cpu_ms=%.2f", idle_hidden_ms);
    check(idle_hidden_ms < 100.0, "idle pump for 1 s hidden uses near-zero CPU (%.2f ms)",
          idle_hidden_ms);

    wf_ui_debug_open();
    get_metrics(&before);
    wf_ui_pump(0.5);
    wf_ui_pump(0.5);
    get_metrics(&after);
    double idle_open_ms = (double)(after.cpu100ns - before.cpu100ns) / 10000.0;
    log_line("metrics idle_open_1s cpu_ms=%.2f", idle_open_ms);
    check(idle_open_ms < 100.0, "idle pump for 1 s open uses near-zero CPU (%.2f ms)",
          idle_open_ms);

    /* Pump wakes promptly when input is queued while the popover is open. */
    if (!wf_ui_is_open()) wf_ui_debug_open();
    ULONGLONG pump_start = GetTickCount64();
    PostMessageW(wf_ui_debug_hwnd(), WM_KEYDOWN, VK_TAB, 0);
    wf_ui_pump(1.5);
    ULONGLONG pump_elapsed = GetTickCount64() - pump_start;
    log_line("metrics pump_wake_ms=%llu", pump_elapsed);
    check(pump_elapsed < 500, "pump returns early on queued key input (%llu ms)", pump_elapsed);
    check(wf_ui_debug_focused() == WF_CTRL_SCAN, "pump dispatched the queued Tab key");
    SendMessageW(wf_ui_debug_hwnd(), WM_KEYDOWN, VK_ESCAPE, 0);

    /* Many open/update/close cycles. */
    get_metrics(&before);
    for (int i = 0; i < 100; i++) {
        wf_ui_debug_close();
        run_update(JSON_LIVE_GOOD);
        wf_ui_debug_open();
        run_update(JSON_LIVE_WEAK);
        SendMessageW(wf_ui_debug_hwnd(), WM_MOUSEMOVE, 0, MAKELPARAM(240, 130));
        wf_ui_debug_close();
    }
    wf_ui_take_clicks();
    get_metrics(&after);
    log_line("metrics open_close_cycles=100 handles=%ld gdi=%ld user=%ld",
             (long)(after.handles - before.handles), (long)(after.gdi - before.gdi),
             (long)(after.user - before.user));
    check(after.handles <= before.handles + 8, "100 open/close cycles do not leak handles (+%ld)",
          (long)(after.handles - before.handles));
    check(after.gdi <= before.gdi + 8 && after.user <= before.user + 8,
          "100 open/close cycles do not leak GDI/USER objects (+%ld/+%ld)",
          (long)(after.gdi - before.gdi), (long)(after.user - before.user));
}

typedef struct {
    DWORD pid;
    HWND found;
} AppWindowSearch;

static BOOL CALLBACK find_app_window_cb(HWND hwnd, LPARAM lp) {
    AppWindowSearch *search = (AppWindowSearch *)lp;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != search->pid) return TRUE;
    wchar_t cls[64];
    if (GetClassNameW(hwnd, cls, 64) && wcscmp(cls, L"WhyfyPopoverWindow") == 0) {
        search->found = hwnd;
        return FALSE;
    }
    return TRUE;
}

static HWND find_app_window(DWORD pid, int timeout_ms) {
    AppWindowSearch search;
    search.pid = pid;
    search.found = NULL;
    for (int waited = 0; waited <= timeout_ms; waited += 40) {
        EnumWindows(find_app_window_cb, (LPARAM)&search);
        if (search.found) return search.found;
        Sleep(40);
    }
    return NULL;
}

static int console_check_helper(DWORD pid) {
    /* Detach from any console first so the result reflects the target only. */
    FreeConsole();
    if (AttachConsole(pid)) {
        printf("HAS_CONSOLE");
        FreeConsole();
        return 1;
    }
    DWORD err = GetLastError();
    if (err == ERROR_INVALID_HANDLE) {
        printf("NO_CONSOLE");
        return 0;
    }
    printf("ATTACH_ERROR_%lu", (unsigned long)err);
    return 1;
}

static int check_no_console_process(const wchar_t *self_exe, DWORD pid, char *out, size_t out_cap) {
    wchar_t cmd[4096];
    _snwprintf(cmd, sizeof(cmd) / sizeof(cmd[0]) - 1, L"\"%ls\" --console-check %lu",
               self_exe, (unsigned long)pid);
    cmd[sizeof(cmd) / sizeof(cmd[0]) - 1] = 0;
    SECURITY_ATTRIBUTES sa;
    memset(&sa, 0, sizeof(sa));
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE rd = NULL, wr = NULL;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return 0;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = NULL;
    si.hStdOutput = wr;
    si.hStdError = wr;
    memset(&pi, 0, sizeof(pi));
    int launched = CreateProcessW(NULL, cmd, NULL, NULL, TRUE, DETACHED_PROCESS, NULL, NULL, &si, &pi);
    CloseHandle(wr);
    if (!launched) {
        CloseHandle(rd);
        return 0;
    }
    char buf[512];
    DWORD got = 0, total = 0;
    while (total + 1 < sizeof(buf) &&
           ReadFile(rd, buf + total, (DWORD)(sizeof(buf) - 1 - total), &got, NULL) && got > 0) {
        total += got;
    }
    buf[total] = 0;
    WaitForSingleObject(pi.hProcess, 10000);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(rd);
    if (out && out_cap) {
        strncpy(out, buf, out_cap - 1);
        out[out_cap - 1] = 0;
    }
    return code == 0 && strstr(buf, "NO_CONSOLE") != NULL;
}

static wchar_t g_app_env[65536];

static int build_app_env(const wchar_t *out_dir) {
    wchar_t appdata[1024], local[1024];
    if (wcslen(out_dir) + 32 >= sizeof(appdata) / sizeof(appdata[0])) return 0;
    wcscpy(appdata, out_dir);
    wcscat(appdata, L"\\whyfy-appdata");
    wcscpy(local, out_dir);
    wcscat(local, L"\\whyfy-local");
    CreateDirectoryW(appdata, NULL);
    CreateDirectoryW(local, NULL);
    size_t pos = 0;
    LPWSTR env = GetEnvironmentStringsW();
    if (env) {
        for (LPWSTR p = env; *p; p += wcslen(p) + 1) {
            if (_wcsnicmp(p, L"APPDATA=", 8) == 0 || _wcsnicmp(p, L"LOCALAPPDATA=", 13) == 0) continue;
            size_t len = wcslen(p) + 1;
            if (pos + len + 260 >= 65536) {
                FreeEnvironmentStringsW(env);
                return 0;
            }
            memcpy(g_app_env + pos, p, len * sizeof(wchar_t));
            pos += len;
        }
        FreeEnvironmentStringsW(env);
    }
    const wchar_t *pre = L"APPDATA=";
    size_t plen = wcslen(pre);
    memcpy(g_app_env + pos, pre, plen * sizeof(wchar_t)); pos += plen;
    size_t alen = wcslen(appdata);
    memcpy(g_app_env + pos, appdata, (alen + 1) * sizeof(wchar_t)); pos += alen + 1;
    const wchar_t *pre2 = L"LOCALAPPDATA=";
    size_t plen2 = wcslen(pre2);
    memcpy(g_app_env + pos, pre2, plen2 * sizeof(wchar_t)); pos += plen2;
    size_t llen = wcslen(local);
    memcpy(g_app_env + pos, local, (llen + 1) * sizeof(wchar_t)); pos += llen + 1;
    g_app_env[pos] = 0;
    return 1;
}

static void test_real_app_probe(void) {
    wchar_t whyfy[1024];
    DWORD n = GetEnvironmentVariableW(L"WF_WHYFY_EXE", whyfy, 1024);
    if (n == 0 || n >= 1024) {
        check(0, "WF_WHYFY_EXE is set for the real app probe");
        return;
    }
    wchar_t full[1024];
    if (GetFullPathNameW(whyfy, 1024, full, NULL) == 0) {
        check(0, "real app probe resolves WF_WHYFY_EXE");
        return;
    }
    wchar_t self[1024];
    if (!GetModuleFileNameW(NULL, self, 1024)) return;
    if (!build_app_env(g_out_w)) {
        check(0, "real app probe builds an isolated environment block");
        return;
    }
    wchar_t cmd[2048];
    _snwprintf(cmd, sizeof(cmd) / sizeof(cmd[0]) - 1, L"\"%ls\"", full);
    cmd[sizeof(cmd) / sizeof(cmd[0]) - 1] = 0;
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    memset(&pi, 0, sizeof(pi));
    BOOL launched = CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_UNICODE_ENVIRONMENT,
                                   g_app_env, g_out_w, &si, &pi);
    check(launched != 0, "real whyfy.exe launches with no arguments (error %lu)",
          (unsigned long)GetLastError());
    if (!launched) return;

    HWND app_hwnd = find_app_window(pi.dwProcessId, 4000);
    Sleep(1000);
    int alive = WaitForSingleObject(pi.hProcess, 0) == WAIT_TIMEOUT;
    check(alive && app_hwnd != NULL, "real whyfy.exe stays alive with its popover window");
    if (!app_hwnd) {
        TerminateProcess(pi.hProcess, 1);
        WaitForSingleObject(pi.hProcess, 2000);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return;
    }
    check(!IsWindowVisible(app_hwnd), "real app starts with its popover hidden");

    NOTIFYICONIDENTIFIER id;
    memset(&id, 0, sizeof(id));
    id.cbSize = sizeof(id);
    id.hWnd = app_hwnd;
    id.uID = 1;
    RECT icon_rect;
    HRESULT hr = Shell_NotifyIconGetRect(&id, &icon_rect);
    check(SUCCEEDED(hr), "real app tray icon is registered with Explorer (hr=0x%08lX)",
          (unsigned long)hr);

    char console_out[512];
    int no_console = check_no_console_process(self, pi.dwProcessId, console_out, sizeof(console_out));
    check(no_console, "real app has no console window (%s)", console_out);

    PostMessageW(app_hwnd, WM_APP + 1, 0, MAKELPARAM(NIN_SELECT, 1));
    int opened = 0;
    for (int i = 0; i < 60; i++) {
        if (IsWindowVisible(app_hwnd)) {
            opened = 1;
            break;
        }
        Sleep(50);
    }
    check(opened, "real app popover opens from its tray notification icon");

    PostMessageW(app_hwnd, WM_KEYDOWN, VK_END, 0);
    PostMessageW(app_hwnd, WM_KEYDOWN, VK_RETURN, 0);
    DWORD wait_rc = WaitForSingleObject(pi.hProcess, 5000);
    DWORD exit_code = 0xFFFFFFFF;
    GetExitCodeProcess(pi.hProcess, &exit_code);
    check(wait_rc == WAIT_OBJECT_0 && exit_code == 0,
          "real app quits cleanly through its Quit control (exit %lu)", (unsigned long)exit_code);
    if (wait_rc != WAIT_OBJECT_0) {
        TerminateProcess(pi.hProcess, 1);
        WaitForSingleObject(pi.hProcess, 2000);
    }
    wchar_t status_path[1200];
    wcscpy(status_path, g_out_w);
    wcscat(status_path, L"\\whyfy-local\\Whyfy\\status.txt");
    check(GetFileAttributesW(status_path) == INVALID_FILE_ATTRIBUTES,
          "real app removed its status file on quit");
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}

static int read_version_wide(wchar_t *out, size_t out_cap) {
    if (!out || out_cap == 0) return 0;
    FILE *f = fopen("VERSION", "rb");
    if (!f) return 0;
    char buf[64];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    while (n > 0 && (buf[n - 1] == '\r' || buf[n - 1] == '\n' || buf[n - 1] == ' ' || buf[n - 1] == '\t')) n--;
    size_t start = 0;
    while (start < n && (buf[start] == ' ' || buf[start] == '\t')) start++;
    if (start == n) return 0;
    int w = MultiByteToWideChar(CP_UTF8, 0, buf + start, (int)(n - start), out, (int)(out_cap - 1));
    if (w <= 0) return 0;
    out[w] = L'\0';
    return 1;
}

static void test_console_probe(void) {
    wchar_t whyfy[1024];
    DWORD n = GetEnvironmentVariableW(L"WF_WHYFY_EXE", whyfy, 1024);
    if (n == 0 || n >= 1024) {
        check(0, "WF_WHYFY_EXE is set for console and real-app probes");
        return;
    }
    wchar_t version[64];
    if (!read_version_wide(version, sizeof(version) / sizeof(version[0]))) {
        check(0, "VERSION file is readable for the --version probe");
        return;
    }
    wchar_t expected_version[128];
    _snwprintf(expected_version, sizeof(expected_version) / sizeof(expected_version[0]) - 1,
               L"whyfy %ls (Blood)", version);
    expected_version[sizeof(expected_version) / sizeof(expected_version[0]) - 1] = 0;
    wchar_t self[1024];
    if (!GetModuleFileNameW(NULL, self, 1024)) return;
    char out[1024];
    int ok = run_console_probe(self, whyfy, L"--version", expected_version, 0, out, sizeof(out));
    check(ok, "terminal/console: whyfy --version prints to attached console (%s)", out);
    ok = run_console_probe(self, whyfy, L"--help", L"usage: whyfy", 0, out, sizeof(out));
    check(ok, "terminal/console: whyfy --help prints to attached console (%s)", out);
    ok = run_console_probe(self, whyfy, L"--status", L"Whyfy is not running", 1, out, sizeof(out));
    check(ok, "terminal/console: whyfy --status prints to attached console (%s)", out);
}

int wf_test_run(void) {
    int argc = 0;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc >= 6 && wcscmp(argv[1], L"--console-helper") == 0) {
        int expected_exit = _wtoi(argv[5]);
        int rc = console_helper_full(argv[2], argv[3], argv[4], expected_exit);
        LocalFree(argv);
        return rc;
    }
    if (argv && argc >= 3 && wcscmp(argv[1], L"--console-check") == 0) {
        int rc = console_check_helper((DWORD)_wtoi(argv[2]));
        LocalFree(argv);
        return rc;
    }
    if (argv) LocalFree(argv);

    wchar_t raw_out[1024];
    if (!GetEnvironmentVariableW(L"WF_TEST_OUT", raw_out, 1024)) {
        wcscpy(raw_out, L"build\\ui-artifacts");
    }
    if (GetFullPathNameW(raw_out, 1024, g_out_w, NULL) == 0) wcscpy(g_out_w, raw_out);
    CreateDirectoryW(g_out_w, NULL);
    wide_to_utf8(g_out_w, g_out_u8, sizeof(g_out_u8));
    wchar_t report_path[1100];
    join_wide(report_path, sizeof(report_path) / sizeof(report_path[0]), g_out_w, L"report.txt");
    g_report = CreateFileW(report_path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, NULL);

    log_line("== Whyfy Windows UI proof harness ==");
    wf_app_init();
    wf_ui_init();
    HWND hwnd = wf_ui_debug_hwnd();
    check(hwnd != NULL, "wf_ui_init creates the popover window");
    DPI_AWARENESS_CONTEXT ctx = GetThreadDpiAwarenessContext();
    int pmv2 = AreDpiAwarenessContextsEqual(ctx, DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    check(pmv2, "linked manifest sets PerMonitorV2 DPI awareness");

    int shots = test_snapshots();
    log_line("rendered %d state snapshots (light/dark x 100/200%) plus high contrast/focus", shots);
    test_tray_icons();
    test_tray_and_model();
    test_positioning();
    test_live_placement();
    test_json_validation();
    test_numeric_bounds();
    test_work_area_bounds();
    test_window_lifecycle();
    test_mouse_controls();
    test_context_click();
    test_keyboard();
    test_accessibility();
    test_performance_and_handles();
    test_console_probe();

    /* Cleanup removes the icon and destroys the window. */
    wf_ui_debug_send_taskbar_created();
    WfDebugTrayState before, after;
    wf_ui_debug_tray_state(&before);
    HWND old_hwnd = hwnd;
    wf_ui_debug_shutdown();
    wf_ui_debug_tray_state(&after);
    check(!IsWindow(old_hwnd), "shutdown destroys the popover window");
    check(after.added == 0 && after.remove_calls >= before.remove_calls + (before.added ? 1 : 0),
          "shutdown removes the notification icon (remove_calls %d -> %d)",
          before.remove_calls, after.remove_calls);

    test_real_app_probe();

    log_line("RESULT %s checks=%d failures=%d", g_failures == 0 ? "PASS" : "FAIL",
             g_checks, g_failures);
    if (g_report != INVALID_HANDLE_VALUE) CloseHandle(g_report);
    return g_failures == 0 ? 0 : 1;
}
