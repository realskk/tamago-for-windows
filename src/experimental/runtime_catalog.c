/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "runtime_catalog.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <limits.h>

static int fail(char *error, size_t size, const char *file, unsigned line, const char *reason) {
    snprintf(error, size, "%s:%u: %s", file, line, reason); return 0;
}
static int letter(unsigned char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static int digit(unsigned char c) { return c >= '0' && c <= '9'; }
static int name(const char *s, size_t max, int lower) {
    size_t i;
    if (!*s || strlen(s) >= max) return 0;
    for (i = 0; s[i]; ++i)
        if (!(letter(s[i]) && (!lower || s[i] >= 'a')) && !digit(s[i]) && s[i] != '_' && s[i] != '-') return 0;
    return 1;
}
static int relative(const char *s) {
    const char *p = s, *start = s;
    if (!*s || *s == '/') return 0;
    for (;;) {
        if (!*p || *p == '/') {
            size_t n = (size_t)(p - start);
            if (!n || (n == 1 && *start == '.') || (n == 2 && !strncmp(start, "..", 2))) return 0;
            if (!*p) return 1;
            start = p + 1;
        } else if (!letter(*p) && !digit(*p) && *p != '_' && *p != '-' && *p != '.') return 0;
        ++p;
    }
}
static int integer(const char *s, int low, int high, int *out) {
    char *end; long n;
    const char *p = s;
    if (*p == '-') ++p;
    if (!*p) return 0;
    while (*p) if (!digit(*p++)) return 0;
    errno = 0; n = strtol(s, &end, 10);
    if (errno || *end || n < low || n > high) return 0;
    *out = (int)n; return 1;
}
static char *trim(char *s) {
    char *end;
    while (*s == ' ' || *s == '\t') ++s;
    end = s + strlen(s);
    while (end > s && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r')) --end;
    *end = 0; return s;
}
static char *copy_text(const char *data, size_t size, size_t limit) {
    char *text;
    size_t i;
    if (!size || size > limit || memchr(data, 0, size)) return NULL;
    /* ASCII設定値とUTF-8コメントを受け付ける。UTF-16は拒否する。 */
    for (i = 0; i < size;) {
        unsigned char c = (unsigned char)data[i++];
        unsigned n, value, minimum;
        if (c < 128) { if (c < 32 && c != '\n' && c != '\r' && c != '\t') return NULL; continue; }
        if (c >= 0xc2 && c <= 0xdf) { n = 1; value = c & 31; minimum = 128; }
        else if (c >= 0xe0 && c <= 0xef) { n = 2; value = c & 15; minimum = 2048; }
        else if (c >= 0xf0 && c <= 0xf4) { n = 3; value = c & 7; minimum = 65536; }
        else return NULL;
        while (n--) { if (i >= size || ((unsigned char)data[i] & 0xc0) != 0x80) return NULL; value = (value << 6) | (data[i++] & 63); }
        if (value < minimum || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff)) return NULL;
    }
    text = malloc(size + 1);
    if (!text) return NULL;
    memcpy(text, data, size); text[size] = 0;
    if (size >= 3 && !memcmp(text, "\xef\xbb\xbf", 3)) memmove(text, text + 3, size - 2);
    return text;
}
static char *next_line(char **cursor) {
    char *line = *cursor, *end;
    if (!line) return NULL;
    end = strchr(line, '\n');
    if (end) { *end = 0; *cursor = end + 1; } else *cursor = NULL;
    return line;
}
static int server_valid(const char *s) {
    const char *colon = strchr(s, ':');
    const char *p;
    int offset;
    if (!colon || colon == s || !integer(colon + 1, 0, 65535 - 22273, &offset)) return 0;
    for (p = s; p < colon; ++p) if (!letter(*p) && !digit(*p) && *p != '.' && *p != '-') return 0;
    return 1;
}
static int path(struct wnn_runtime_catalog *c, const char *input, char *out) {
    char expanded[256];
    size_t used = 0, n;
    while (*input) {
        if (!strncmp(input, "{user}", 6)) {
            n = strlen(c->user);
            if (used + n >= sizeof(expanded)) return 0;
            memcpy(expanded + used, c->user, n); used += n; input += 6;
        } else {
            if (used + 1 >= sizeof(expanded)) return 0;
            expanded[used++] = *input++;
        }
    }
    expanded[used] = 0;
    if (!relative(expanded) || strlen(c->root) + used >= 100) return 0;
    strcpy(out, c->root); strcat(out, expanded); return 1;
}
int wnn_config_parse(struct wnn_runtime_catalog *c, const char *data, size_t size, char *error, size_t capacity) {
    static const char *keys[] = {"version", "server", "dictionary_root", "user", "catalog", "fuzokugo", "parameters"};
    char *text = copy_text(data, size, WNN_CONFIG_LIMIT), *cursor = text, *line, *value, *key;
    char grammar[100] = "";
    unsigned mask = 0, row = 0, i;
    int ok = 0;
    memset(c, 0, sizeof(*c));
    if (!text) return fail(error, capacity, "config", 0, "empty, oversized, or invalid UTF-8 file");
    while ((line = next_line(&cursor)) != NULL) {
        ++row; key = trim(line);
        if (!*key || *key == '#') continue;
        value = strchr(key, '=');
        if (!value) { fail(error, capacity, "config", row, "expected key=value"); goto done; }
        *value++ = 0; key = trim(key); value = trim(value);
        for (i = 0; i < 7 && strcmp(key, keys[i]); ++i) {}
        if (i == 7 || (mask & (1u << i))) { fail(error, capacity, "config", row, "unknown or duplicate key"); goto done; }
        mask |= 1u << i;
        switch (i) {
        case 0: if (strcmp(value, "1")) goto bad; break;
        case 1: if (strlen(value) >= sizeof(c->server) || !server_valid(value)) goto bad; strcpy(c->server, value); break;
        case 2: {
            size_t length = strlen(value);
            if (length < 2 || length >= sizeof(c->root) || *value != '/' || value[length - 1] != '/') goto bad;
            value[length - 1] = 0;
            if (!relative(value + 1)) goto bad;
            value[length - 1] = '/'; strcpy(c->root, value); break;
        }
        case 3: if (!name(value, sizeof(c->user), 0)) goto bad; strcpy(c->user, value); break;
        case 4: if (strlen(value) >= sizeof(c->catalog) || !relative(value) || strchr(value, '/')) goto bad; strcpy(c->catalog, value); break;
        case 5: if (strlen(value) >= sizeof(grammar)) goto bad; strcpy(grammar, value); break;
        case 6: {
            unsigned j;
            char *p = value, *end;
            for (j = 0; j < 17; ++j) {
                while (*p == ' ' || *p == '\t') ++p;
                end = p; while (*end && *end != ' ' && *end != '\t') ++end;
                if (*end) *end++ = 0;
                if (!integer(p, -1000000, 1000000, &c->parameters[j])) goto bad;
                p = end;
            }
            if (*trim(p) || c->parameters[0] < 1 || c->parameters[0] > 256 || c->parameters[1] < 1 || c->parameters[1] > 256) goto bad;
            break;
        }
        }
        continue;
bad:   fail(error, capacity, "config", row, keys[i]); goto done;
    }
    if (mask != 127) { fail(error, capacity, "config", 0, "missing required key"); goto done; }
    if (!path(c, grammar, c->grammar)) { fail(error, capacity, "config", 0, "invalid fuzokugo path"); goto done; }
    ok = 1;
done: free(text); return ok;
}
int wnn_catalog_parse(struct wnn_runtime_catalog *c, const char *data, size_t size, char *error, size_t capacity) {
    char *text = copy_text(data, size, WNN_TSV_LIMIT), *cursor = text, *line;
    unsigned number = 0, i;
    int ok = 0;
    c->count = 0;
    if (!text) return fail(error, capacity, "catalog", 0, "empty, oversized, or invalid UTF-8 file");
    while ((line = next_line(&cursor)) != NULL) {
        char *fields[6], *p, *start;
        struct probe_dictionary *r;
        unsigned n = c->count;
        ++number;
        start = line; while (*start == ' ' || *start == '\t') ++start;
        if (!*start || *start == '#' || (*start == '\r' && !start[1])) continue;
        fields[0] = line;
        for (i = 1; i < 6; ++i) {
            p = strchr(fields[i - 1], '\t');
            if (!p) goto bad;
            *p = 0; fields[i] = p + 1;
        }
        if (strchr(fields[5], '\t') || n >= WNN_CATALOG_LIMIT) goto bad;
        for (i = 0; i < 6; ++i) fields[i] = trim(fields[i]);
        r = &c->rows[n]; memset(r, 0, sizeof(*r));
        if (!name(fields[0], sizeof(c->ids[n]), 1) || !path(c, fields[1], c->bodies[n])) goto bad;
        strcpy(c->ids[n], fields[0]); r->id = c->ids[n]; r->body = c->bodies[n];
        if (strcmp(fields[2], "-")) {
            if (!path(c, fields[2], c->frequencies[n])) goto bad;
            r->frequency = c->frequencies[n];
        }
        if (!integer(fields[3], -1000, 1000, &r->priority)
            || !integer(fields[4], 0, 1, &r->body_writable) || strlen(fields[4]) != 1
            || !integer(fields[5], 0, 1, &r->frequency_writable) || strlen(fields[5]) != 1
            || (!r->frequency && r->frequency_writable && !r->body_writable)) goto bad;
        for (i = 0; i < n; ++i) if (!strcmp(c->rows[i].id, r->id) || !strcmp(c->rows[i].body, r->body)) goto bad;
        ++c->count; continue;
bad:   fail(error, capacity, "catalog", number, "invalid row, duplicate dictionary, or too many dictionaries"); goto done;
    }
    if (!c->count) { fail(error, capacity, "catalog", 0, "no dictionaries"); goto done; }
    ok = 1;
done: free(text); if (!ok) c->count = 0; return ok;
}
