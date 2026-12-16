/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "runtime_catalog.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static struct wnn_runtime_catalog catalog;
static char error[256];
static const char config[] =
    "version=1\nserver=127.0.0.1:0\ndictionary_root=/usr/share/wnn/ja_JP/dic/\nuser=skk\n"
    "catalog=wnn-dictionaries.tsv\nfuzokugo=pubdic/full.fzk\n"
    "parameters=2 10 2 45 100 200 5 1 40 -100 200 -100 200 80 200 200 200\n";
static void require(int ok, const char *message) {
    if (!ok) { fprintf(stderr, "FAIL %s (%s)\n", message, error); exit(1); }
}
static int parse(const char *s) { return wnn_catalog_parse(&catalog, s, strlen(s), error, sizeof(error)); }
static void bad_config(const char *from, const char *to) {
    char text[2048];
    const char *p = strstr(config, from);
    require(p != NULL, "test substitution");
    snprintf(text, sizeof(text), "%.*s%s%s", (int)(p - config), config, to, p + strlen(from));
    require(!wnn_config_parse(&catalog, text, strlen(text), error, sizeof(error)), "reject malformed config");
}
int main(void) {
    char rows[32768], line[256], bom[2048];
    unsigned n, i;
    const char invalid_utf8[] = {(char)0xc0, (char)0x80, 0};
    require(wnn_config_parse(&catalog, config, strlen(config), error, sizeof(error)), "valid config");
    require(!strcmp(catalog.grammar, "/usr/share/wnn/ja_JP/dic/pubdic/full.fzk"), "root expansion");
    require(parse("ud\tusr/{user}/ud\t-\t5\t1\t1\n"), "one internal dictionary");
    require(catalog.count == 1 && catalog.rows[0].frequency == NULL
        && !strcmp(catalog.rows[0].body, "/usr/share/wnn/ja_JP/dic/usr/skk/ud"), "user substitution");
    for (n = 1; n <= 65; ++n) {
        rows[0] = 0;
        for (i = 0; i < n; ++i) {
            snprintf(line, sizeof(line), "d%u\tpubdic/d%u.dic\tusr/{user}/d%u.h\t-15\t0\t1\r\n", i, i, i);
            strcat(rows, line);
        }
        if (n <= 64) require(parse(rows) && catalog.count == n, "variable dictionary count including 28");
        else require(!parse(rows) && catalog.count == 0, "limit rejects entire inventory");
    }
    require(!parse("a\ta\t-\t1\t1\t1\na\tb\t-\t1\t1\t1\n"), "duplicate id");
    require(!parse("a\ta\t-\t1\t1\t1\nb\ta\t-\t1\t1\t1\n"), "duplicate body");
    require(!parse("a\t../a\t-\t1\t1\t1\n"), "traversal");
    require(!parse("a\t/a\t-\t1\t1\t1\n"), "absolute TSV path");
    require(!parse("a\ta\t-\t1\t0\t1\n"), "internal writable frequency needs writable body");
    require(!parse("a\ta\t-\t1\t1\t1\textra\n"), "extra field");
    require(!parse("a\ta\t-\t1\t1\t1\t\n"), "empty extra field");
    require(!parse("a\ta\t-\t99999999999999999999\t1\t1\n"), "priority overflow");
    require(!parse("a\ta\t-\t1\t1\t\n"), "missing flag");
    require(!parse("# no dictionaries\n"), "empty catalog");
    require(!parse(invalid_utf8), "invalid UTF-8");
    require(!wnn_catalog_parse(&catalog, "a\0b", 3, error, sizeof(error)), "embedded NUL");
    require(parse("\xef\xbb\xbf# UTF-8\r\n\r\na\ta\t-\t1\t1\t1\r\n"), "BOM and CRLF");
    bad_config("server=127.0.0.1:0", "server=127.0.0.1:99999");
    bad_config("version=1", "version=2");
    bad_config("user=skk", "user=../skk");
    bad_config("catalog=wnn-dictionaries.tsv", "catalog=../inventory.tsv");
    bad_config("dictionary_root=/usr/share/wnn/ja_JP/dic/", "dictionary_root=/usr/../dic/");
    bad_config("fuzokugo=pubdic/full.fzk", "fuzokugo=../full.fzk");
    bad_config("parameters=2 10 2 45 100 200 5 1 40 -100 200 -100 200 80 200 200 200", "parameters=2 10");
    bad_config("version=1", "version=1\nversion=1");
    bad_config("version=1", "unknown=1");
    snprintf(bom, sizeof(bom), "\xef\xbb\xbf%s", config);
    require(wnn_config_parse(&catalog, bom, strlen(bom), error, sizeof(error)), "config BOM");
    require(!wnn_config_parse(&catalog, "version=1", 9, error, sizeof(error)), "missing config keys");
    puts("RUNTIME_CATALOG_TEST_OK counts=1..64 malformed_and_permissions_rejected"); return 0;
}
