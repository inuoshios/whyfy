/*
 * Windows system backend for the wf_* contract in native/whyfy.h:
 * logging, opening logs and Location settings, start-at-login (per-user Run
 * key with a quoted path), single instance (per-session named mutex) and
 * process id. Every path uses wide-character Win32 APIs after strict UTF-8
 * conversion so non-ASCII user names work. Paths longer than MAX_PATH are not
 * given a \\?\ prefix here (documented limitation; relies on longPathAware).
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include "../whyfy.h"
#include "wifi_internal.h"

#include <windows.h>
#include <shellapi.h>

#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define WF_RUN_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"
#define WF_RUN_VALUE L"Whyfy"
#define WF_LOCATION_SETTINGS_URI L"ms-settings:privacy-location"
#define WF_MUTEX_NAME L"Local\\Whyfy.SingleInstance"

static wchar_t *utf8_to_wide_path(const uint8_t *bytes, uint64_t len) {
    if (bytes == NULL || len == 0 || len > (uint64_t)INT_MAX) {
        return NULL;
    }
    if (memchr(bytes, 0, (size_t)len) != NULL) {
        return NULL;
    }
    int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char *)bytes,
                                    (int)len, NULL, 0);
    if (count <= 0) {
        return NULL;
    }
    wchar_t *wide = (wchar_t *)malloc(((size_t)count + 1u) * sizeof(wchar_t));
    if (wide == NULL) {
        return NULL;
    }
    int written = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char *)bytes,
                                      (int)len, wide, count);
    if (written != count) {
        free(wide);
        return NULL;
    }
    wide[count] = L'\0';
    for (int i = 0; i < count; ++i) {
        if (wide[i] == L'/') {
            wide[i] = L'\\';
        }
    }
    return wide;
}

static void ensure_parent_dirs(wchar_t *path) {
    if (path == NULL) {
        return;
    }
    for (size_t i = 1; path[i] != L'\0'; ++i) {
        if (path[i] == L'\\') {
            if (i == 2 && path[1] == L':') {
                continue;
            }
            wchar_t saved = path[i];
            path[i] = L'\0';
            if (path[0] != L'\0') {
                CreateDirectoryW(path, NULL);
            }
            path[i] = saved;
        }
    }
}

static int write_bytes(HANDLE file, const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    while (len > 0) {
        DWORD chunk = len > 0x7FFFFFFFu ? 0x7FFFFFFFu : (DWORD)len;
        DWORD written = 0;
        if (!WriteFile(file, p, chunk, &written, NULL) || written == 0) {
            return 0;
        }
        p += written;
        len -= written;
    }
    return 1;
}

void wf_log_append(const uint8_t *path, uint64_t path_len,
                   const uint8_t *line, uint64_t line_len) {
    wchar_t *wpath = utf8_to_wide_path(path, path_len);
    if (wpath == NULL) {
        return;
    }
    ensure_parent_dirs(wpath);
    SYSTEMTIME st;
    GetLocalTime(&st);
    char stamp[40];
    int stamp_len = snprintf(stamp, sizeof(stamp), "%04u-%02u-%02u %02u:%02u:%02u ",
                             (unsigned)st.wYear, (unsigned)st.wMonth, (unsigned)st.wDay,
                             (unsigned)st.wHour, (unsigned)st.wMinute, (unsigned)st.wSecond);
    if (stamp_len <= 0 || (size_t)stamp_len >= sizeof(stamp)) {
        free(wpath);
        return;
    }
    HANDLE file = CreateFileW(wpath, GENERIC_WRITE,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        free(wpath);
        return;
    }
    LARGE_INTEGER zero;
    zero.QuadPart = 0;
    if (SetFilePointerEx(file, zero, NULL, FILE_END)) {
        if (write_bytes(file, stamp, (size_t)stamp_len) && line_len <= (uint64_t)SIZE_MAX) {
            if (line != NULL && line_len > 0) {
                write_bytes(file, line, (size_t)line_len);
            }
            static const char newline = '\n';
            write_bytes(file, &newline, 1);
        }
    }
    CloseHandle(file);
    free(wpath);
}

int32_t wf_open_logs(const uint8_t *path, uint64_t len) {
    wchar_t *wpath = utf8_to_wide_path(path, len);
    if (wpath == NULL) {
        return -1;
    }
    ensure_parent_dirs(wpath);
    HANDLE file = CreateFileW(wpath, GENERIC_WRITE,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file != INVALID_HANDLE_VALUE) {
        CloseHandle(file);
    }
    if (GetFileAttributesW(wpath) == INVALID_FILE_ATTRIBUTES) {
        free(wpath);
        return -1;
    }
    HINSTANCE result = ShellExecuteW(NULL, L"open", wpath, NULL, NULL, SW_SHOWNORMAL);
    free(wpath);
    return ((INT_PTR)result > 32) ? 0 : -1;
}

int32_t wf_open_location_settings(void) {
    HINSTANCE result = ShellExecuteW(NULL, L"open", WF_LOCATION_SETTINGS_URI, NULL, NULL,
                                     SW_SHOWNORMAL);
    if ((INT_PTR)result > 32) {
        wf_location_note_settings_opened();
        return 0;
    }
    return -1;
}

static wchar_t *get_exe_path(void) {
    DWORD cap = 32768;
    wchar_t *buffer = (wchar_t *)malloc((size_t)cap * sizeof(wchar_t));
    if (buffer == NULL) {
        return NULL;
    }
    DWORD len = GetModuleFileNameW(NULL, buffer, cap);
    if (len == 0 || len >= cap) {
        free(buffer);
        return NULL;
    }
    buffer[len] = L'\0';
    return buffer;
}

static wchar_t *quote_path(const wchar_t *path) {
    if (path == NULL) {
        return NULL;
    }
    size_t len = wcslen(path);
    wchar_t *quoted = (wchar_t *)malloc((len + 3u) * sizeof(wchar_t));
    if (quoted == NULL) {
        return NULL;
    }
    quoted[0] = L'"';
    memcpy(quoted + 1, path, len * sizeof(wchar_t));
    quoted[len + 1] = L'"';
    quoted[len + 2] = L'\0';
    return quoted;
}

int32_t wf_login_item_status(void) {
    wchar_t *exe = get_exe_path();
    if (exe == NULL) {
        return WF_LOGIN_UNAVAILABLE;
    }
    wchar_t *expected = quote_path(exe);
    free(exe);
    if (expected == NULL) {
        return WF_LOGIN_UNAVAILABLE;
    }
    HKEY key = NULL;
    LSTATUS st = RegOpenKeyExW(HKEY_CURRENT_USER, WF_RUN_KEY, 0, KEY_QUERY_VALUE, &key);
    if (st == ERROR_FILE_NOT_FOUND || st == ERROR_PATH_NOT_FOUND) {
        free(expected);
        return WF_LOGIN_NOT_REGISTERED;
    }
    if (st != ERROR_SUCCESS || key == NULL) {
        free(expected);
        return WF_LOGIN_UNAVAILABLE;
    }
    DWORD type = 0;
    DWORD size = 0;
    st = RegQueryValueExW(key, WF_RUN_VALUE, NULL, &type, NULL, &size);
    if (st == ERROR_FILE_NOT_FOUND) {
        RegCloseKey(key);
        free(expected);
        return WF_LOGIN_NOT_REGISTERED;
    }
    if (st != ERROR_SUCCESS) {
        RegCloseKey(key);
        free(expected);
        return WF_LOGIN_UNAVAILABLE;
    }
    if ((type != REG_SZ && type != REG_EXPAND_SZ) || size < sizeof(wchar_t) ||
        size > (1u << 20)) {
        RegCloseKey(key);
        free(expected);
        return WF_LOGIN_NOT_REGISTERED;
    }
    wchar_t *value = (wchar_t *)calloc(1, (size_t)size + sizeof(wchar_t));
    if (value == NULL) {
        RegCloseKey(key);
        free(expected);
        return WF_LOGIN_UNAVAILABLE;
    }
    DWORD read_size = size;
    st = RegQueryValueExW(key, WF_RUN_VALUE, NULL, &type, (LPBYTE)value, &read_size);
    RegCloseKey(key);
    if (st != ERROR_SUCCESS || read_size > size) {
        free(value);
        free(expected);
        return WF_LOGIN_UNAVAILABLE;
    }
    value[size / sizeof(wchar_t)] = L'\0';
    int same = CompareStringOrdinal(value, -1, expected, -1, TRUE) == CSTR_EQUAL;
    free(value);
    free(expected);
    return same ? WF_LOGIN_ENABLED : WF_LOGIN_NOT_REGISTERED;
}

int32_t wf_login_item_set(int32_t on) {
    if (on != 0) {
        wchar_t *exe = get_exe_path();
        if (exe == NULL) {
            return -1;
        }
        wchar_t *quoted = quote_path(exe);
        free(exe);
        if (quoted == NULL) {
            return -1;
        }
        HKEY key = NULL;
        LSTATUS st = RegCreateKeyExW(HKEY_CURRENT_USER, WF_RUN_KEY, 0, NULL,
                                     REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, NULL, &key, NULL);
        if (st != ERROR_SUCCESS || key == NULL) {
            free(quoted);
            return st != ERROR_SUCCESS ? (int32_t)st : -1;
        }
        DWORD bytes = (DWORD)((wcslen(quoted) + 1u) * sizeof(wchar_t));
        st = RegSetValueExW(key, WF_RUN_VALUE, 0, REG_SZ, (const BYTE *)quoted, bytes);
        RegCloseKey(key);
        free(quoted);
        return st == ERROR_SUCCESS ? 0 : (int32_t)st;
    }
    HKEY key = NULL;
    LSTATUS st = RegOpenKeyExW(HKEY_CURRENT_USER, WF_RUN_KEY, 0, KEY_SET_VALUE, &key);
    if (st == ERROR_FILE_NOT_FOUND || st == ERROR_PATH_NOT_FOUND) {
        return 0;
    }
    if (st != ERROR_SUCCESS || key == NULL) {
        return st != ERROR_SUCCESS ? (int32_t)st : -1;
    }
    st = RegDeleteValueW(key, WF_RUN_VALUE);
    RegCloseKey(key);
    if (st == ERROR_SUCCESS || st == ERROR_FILE_NOT_FOUND) {
        return 0;
    }
    return (int32_t)st;
}

static INIT_ONCE g_single_once = INIT_ONCE_STATIC_INIT;
static int32_t g_single_result = -1;
static HANDLE g_single_mutex = NULL;

static BOOL CALLBACK single_instance_init(PINIT_ONCE once, PVOID param, PVOID *context) {
    (void)once;
    (void)param;
    (void)context;
    SetLastError(0);
    HANDLE mutex = CreateMutexW(NULL, FALSE, WF_MUTEX_NAME);
    DWORD err = GetLastError();
    if (mutex == NULL) {
        g_single_result = -1;
        return TRUE;
    }
    if (err == ERROR_ALREADY_EXISTS) {
        CloseHandle(mutex);
        g_single_result = 0;
    } else {
        g_single_mutex = mutex;
        g_single_result = 1;
    }
    return TRUE;
}

int32_t wf_single_instance(void) {
    InitOnceExecuteOnce(&g_single_once, single_instance_init, NULL, NULL);
    (void)g_single_mutex;
    return g_single_result;
}

int32_t wf_process_id(void) {
    DWORD pid = GetCurrentProcessId();
    return pid == 0 ? -1 : (int32_t)pid;
}
