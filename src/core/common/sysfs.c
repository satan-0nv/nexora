/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _GNU_SOURCE /* secure_getenv */
#include "nexora/sysfs.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NX_PATH_MAX 1024

static char g_root[NX_PATH_MAX];
static int g_root_ready;

static void set_root_string(const char *root)
{
    size_t len;

    g_root[0] = '\0';
    if (root && *root) {
        len = strlen(root);
        if (len >= sizeof(g_root)) {
            nx_warn("system root too long, using the real root");
        } else {
            memcpy(g_root, root, len + 1);
            /* "/" and "fixtures/" must not produce "//proc". */
            while (len > 0 && (g_root[len - 1] == '/' || g_root[len - 1] == '\\'))
                g_root[--len] = '\0';
        }
    }
    g_root_ready = 1;
}

static const char *trusted_getenv(const char *name)
{
#ifdef __GLIBC__
    return secure_getenv(name);
#else
    return getenv(name);
#endif
}

void nx_set_root(const char *root)
{
    if (!root || !*root)
        root = trusted_getenv("NEXORA_SYSROOT");
    set_root_string(root);
}

const char *nx_root(void)
{
    if (!g_root_ready)
        nx_set_root(NULL);
    return g_root;
}

NX_PRINTF(3, 0)
static nx_status vpath(char *buf, size_t size, const char *fmt, va_list ap)
{
    const char *root = nx_root();
    size_t root_len = strlen(root);
    int n;

    if (!buf || size == 0 || !fmt)
        return NX_ERR_INVALID;
    if (root_len >= size)
        return NX_ERR_INVALID;
    memcpy(buf, root, root_len);
    n = vsnprintf(buf + root_len, size - root_len, fmt, ap);
    if (n < 0 || (size_t)n >= size - root_len)
        return NX_ERR_INVALID;
    return NX_OK;
}

nx_status nx_path(char *buf, size_t size, const char *fmt, ...)
{
    va_list ap;
    nx_status st;

    va_start(ap, fmt);
    st = vpath(buf, size, fmt, ap);
    va_end(ap);
    return st;
}

void nx_clean(char *s)
{
    if (!s)
        return;
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;

        if (c < 0x20 || c == 0x7f)
            *s = '?';
    }
}

static void rstrip(char *s)
{
    size_t len = strlen(s);

    while (len > 0 && isspace((unsigned char)s[len - 1]))
        s[--len] = '\0';
}

nx_status nx_read_file(const char *path, char *buf, size_t size)
{
    FILE *f;
    size_t n;
    int failed;

    if (!path || !buf || size == 0)
        return NX_ERR_INVALID;
    buf[0] = '\0';
    f = fopen(path, "r");
    if (!f)
        return nx_status_from_errno(errno);
    n = fread(buf, 1, size - 1, f);
    failed = ferror(f);
    fclose(f);
    if (failed)
        return NX_ERR_IO;
    buf[n] = '\0'; /* a NUL inside the data ends the string early */
    rstrip(buf);
    return NX_OK;
}

/* Keeps newlines (multi-line files such as uevent), neutralises other controls. */
static void clean_keep_newlines(char *s)
{
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;

        if ((c < 0x20 && c != '\n') || c == 0x7f)
            *s = '?';
    }
}

NX_PRINTF(3, 0)
static nx_status vread_attr(char *buf, size_t size, const char *fmt, va_list ap)
{
    char path[NX_PATH_MAX];
    nx_status st = vpath(path, sizeof(path), fmt, ap);

    if (st != NX_OK) {
        if (buf && size)
            buf[0] = '\0';
        return st;
    }
    st = nx_read_file(path, buf, size);
    if (st == NX_OK)
        clean_keep_newlines(buf);
    return st;
}

nx_status nx_read_attr_multi(char *buf, size_t size, const char *fmt, ...)
{
    va_list ap;
    nx_status st;

    va_start(ap, fmt);
    st = vread_attr(buf, size, fmt, ap);
    va_end(ap);
    return st;
}

nx_status nx_read_attr(char *buf, size_t size, const char *fmt, ...)
{
    va_list ap;
    nx_status st;
    char *eol;

    va_start(ap, fmt);
    st = vread_attr(buf, size, fmt, ap);
    va_end(ap);
    if (st == NX_OK && (eol = strchr(buf, '\n')) != NULL)
        *eol = '\0'; /* first line only */
    return st;
}

nx_status nx_read_attr_ll(long long *out, const char *fmt, ...)
{
    char buf[64];
    char *start, *end;
    long long value;
    va_list ap;
    nx_status st;

    if (!out)
        return NX_ERR_INVALID;
    va_start(ap, fmt);
    st = vread_attr(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (st != NX_OK)
        return st;
    start = nx_trim(buf);
    if (!*start)
        return NX_ERR_PARSE;
    errno = 0;
    value = strtoll(start, &end, 10);
    if (errno != 0 || *end != '\0')
        return NX_ERR_PARSE;
    *out = value;
    return NX_OK;
}

nx_status nx_read_attr_hex(unsigned long *out, const char *fmt, ...)
{
    char buf[64];
    char *start, *end;
    unsigned long value;
    va_list ap;
    nx_status st;

    if (!out)
        return NX_ERR_INVALID;
    va_start(ap, fmt);
    st = vread_attr(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (st != NX_OK)
        return st;
    start = nx_trim(buf);
    if (!*start || *start == '-')
        return NX_ERR_PARSE;
    errno = 0;
    value = strtoul(start, &end, 16);
    if (errno != 0 || *end != '\0' || end == start)
        return NX_ERR_PARSE;
    *out = value;
    return NX_OK;
}

static int compare_names(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

nx_status nx_list_dir(nx_dirlist *out, const char *fmt, ...)
{
    char path[NX_PATH_MAX];
    DIR *dir;
    struct dirent *ent;
    size_t cap = 0;
    va_list ap;
    nx_status st;

    if (!out)
        return NX_ERR_INVALID;
    out->names = NULL;
    out->count = 0;

    va_start(ap, fmt);
    st = vpath(path, sizeof(path), fmt, ap);
    va_end(ap);
    if (st != NX_OK)
        return st;

    dir = opendir(path);
    if (!dir)
        return nx_status_from_errno(errno);

    while ((ent = readdir(dir)) != NULL) {
        char *copy;

        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0)
            continue;
        if (out->count == cap) {
            size_t new_cap = cap ? cap * 2 : 16;
            char **grown = realloc(out->names, new_cap * sizeof(*grown));

            if (!grown) {
                st = NX_ERR_NOMEM;
                break;
            }
            out->names = grown;
            cap = new_cap;
        }
        copy = nx_strdup(ent->d_name);
        if (!copy) {
            st = NX_ERR_NOMEM;
            break;
        }
        out->names[out->count++] = copy;
    }
    closedir(dir);

    if (st != NX_OK) {
        nx_dirlist_free(out);
        return st;
    }
    if (out->count > 1)
        qsort(out->names, out->count, sizeof(*out->names), compare_names);
    return NX_OK;
}

void nx_dirlist_free(nx_dirlist *list)
{
    if (!list)
        return;
    for (size_t i = 0; i < list->count; i++)
        free(list->names[i]);
    free(list->names);
    list->names = NULL;
    list->count = 0;
}

char *nx_fgets_line(char *buf, size_t size, FILE *f)
{
    size_t len;

    if (!buf || size < 2 || !f || !fgets(buf, (int)(size > INT_MAX ? INT_MAX : size), f))
        return NULL;
    len = strlen(buf);
    if (len > 0 && buf[len - 1] != '\n') {
        int c;

        while ((c = fgetc(f)) != EOF && c != '\n')
            ;
    }
    return buf;
}

char *nx_strdup(const char *s)
{
    size_t len;
    char *copy;

    if (!s)
        return NULL;
    len = strlen(s) + 1;
    copy = malloc(len);
    if (copy)
        memcpy(copy, s, len);
    return copy;
}

void nx_strlcpy(char *dst, const char *src, size_t size)
{
    size_t len;

    if (!dst || size == 0)
        return;
    if (!src)
        src = "";
    len = strlen(src);
    if (len >= size)
        len = size - 1;
    memcpy(dst, src, len);
    dst[len] = '\0';
}

char *nx_trim(char *s)
{
    if (!s)
        return s;
    while (isspace((unsigned char)*s))
        s++;
    rstrip(s);
    return s;
}

int nx_starts_with(const char *s, const char *prefix)
{
    return s && prefix && strncmp(s, prefix, strlen(prefix)) == 0;
}
