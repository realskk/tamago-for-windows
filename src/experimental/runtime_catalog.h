/* SPDX-License-Identifier: LGPL-2.1-or-later */
#pragma once
#include <stddef.h>
#define WNN_CATALOG_LIMIT 64
#define WNN_CONFIG_LIMIT 65536
#define WNN_TSV_LIMIT 262144
struct probe_dictionary {
    char *id, *body, *frequency;
    int priority, body_writable, frequency_writable;
};
struct wnn_runtime_catalog {
    char server[256], root[100], user[64], catalog[128], grammar[100];
    int parameters[17];
    unsigned count;
    struct probe_dictionary rows[WNN_CATALOG_LIMIT];
    char ids[WNN_CATALOG_LIMIT][64];
    char bodies[WNN_CATALOG_LIMIT][100], frequencies[WNN_CATALOG_LIMIT][100];
};
int wnn_config_parse(struct wnn_runtime_catalog *, const char *, size_t, char *, size_t);
int wnn_catalog_parse(struct wnn_runtime_catalog *, const char *, size_t, char *, size_t);
#ifdef _WIN32
#include <wchar.h>
int wnn_catalog_load(struct wnn_runtime_catalog *, const wchar_t *, char *, size_t);
int wnn_catalog_default_path(wchar_t *, size_t);
#endif
