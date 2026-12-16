/* SPDX-License-Identifier: LGPL-2.1-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "runtime_catalog.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int wnn_catalog_default_path(wchar_t *out, size_t capacity) {
    DWORD n = GetEnvironmentVariableW(L"APPDATA", out, (DWORD)capacity);
    const wchar_t suffix[] = L"\\wnn-win-ime\\wnn.conf";
    if (!n || n >= capacity || n + wcslen(suffix) >= capacity) return 0;
    wcscat(out, suffix); return 1;
}
static char *read_text(const wchar_t *path, DWORD limit, size_t *size, char *error, size_t capacity) {
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    LARGE_INTEGER length;
    DWORD got, total = 0;
    char *text = NULL;
    if (file == INVALID_HANDLE_VALUE) { snprintf(error, capacity, "cannot open configuration file (Windows error %lu)", GetLastError()); return NULL; }
    if (!GetFileSizeEx(file, &length) || length.QuadPart < 1 || length.QuadPart > limit) {
        snprintf(error, capacity, "empty or oversized configuration file"); goto done;
    }
    text = malloc((size_t)length.QuadPart + 1);
    if (!text) { snprintf(error, capacity, "out of memory"); goto done; }
    while (total < (DWORD)length.QuadPart) {
        if (!ReadFile(file, text + total, (DWORD)length.QuadPart - total, &got, NULL) || !got) {
            free(text); text = NULL; snprintf(error, capacity, "configuration read failed"); goto done;
        }
        total += got;
    }
    text[total] = 0; *size = total;
done: CloseHandle(file); return text;
}
int wnn_catalog_load(struct wnn_runtime_catalog *c, const wchar_t *filename, char *error, size_t capacity) {
    wchar_t path[32768], *slash;
    char *text;
    size_t size;
    int ok, n;
    if (!filename) {
        if (!wnn_catalog_default_path(path, 32768)) { snprintf(error, capacity, "APPDATA path is unavailable"); return 0; }
    } else {
        if (wcslen(filename) >= 32768) { snprintf(error, capacity, "configuration path too long"); return 0; }
        wcscpy(path, filename);
    }
    text = read_text(path, WNN_CONFIG_LIMIT, &size, error, capacity);
    if (!text) return 0;
    ok = wnn_config_parse(c, text, size, error, capacity); free(text);
    if (!ok) return 0;
    slash = wcsrchr(path, L'\\');
    if (!slash) { snprintf(error, capacity, "configuration path must be absolute"); return 0; }
    ++slash;
    n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, c->catalog, -1, slash, (int)(32768 - (slash - path)));
    if (!n) { snprintf(error, capacity, "catalog path too long"); return 0; }
    text = read_text(path, WNN_TSV_LIMIT, &size, error, capacity);
    if (!text) return 0;
    ok = wnn_catalog_parse(c, text, size, error, capacity); free(text);
    return ok;
}
