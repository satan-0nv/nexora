/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef NEXORA_SYSFS_H
#define NEXORA_SYSFS_H

/*
 * Access to the kernel's pseudo file systems (/sys, /proc) and /etc.
 *
 * Every absolute path goes through a "system root" prefix. It is empty on a
 * running system and points at a fixture tree in tests, so detection code can
 * be exercised without the matching hardware. The root comes from
 * nx_set_root(), else from the NEXORA_SYSROOT environment variable.
 */

#include <stddef.h>
#include <stdio.h>

#include "nexora/errors.h"
#include "nexora/logger.h"

/* NULL or "" restores the default (NEXORA_SYSROOT, else the real root). */
void nx_set_root(const char *root);
/*
 * NEXORA_SYSROOT is meant for tests. It is ignored in set-uid/set-gid
 * processes (secure_getenv). A privileged NEXORA service must never call
 * nx_set_root() with data it did not choose itself.
 */
const char *nx_root(void);

/* Builds root + formatted absolute path. NX_ERR_INVALID if it does not fit. */
nx_status nx_path(char *buf, size_t size, const char *fmt, ...) NX_PRINTF(3, 4);

/*
 * Reads a small text file (an attribute) into buf, truncating to size - 1
 * bytes and stripping trailing whitespace. The path is used as given.
 */
nx_status nx_read_file(const char *path, char *buf, size_t size);

/* Same, with a rooted, formatted path (first line only). */
nx_status nx_read_attr(char *buf, size_t size, const char *fmt, ...) NX_PRINTF(3, 4);

/*
 * Like nx_read_file/nx_read_attr, kernel and firmware strings are untrusted
 * input: control characters (terminal escapes, NUL, CR) are replaced by '?'.
 * nx_read_attr keeps only the first line, so one attribute can never forge
 * extra lines in tool output; nx_read_attr_multi keeps every line (uevent).
 */
nx_status nx_read_attr_multi(char *buf, size_t size, const char *fmt, ...) NX_PRINTF(3, 4);

/* Value of KEY in a multi-line "KEY=value" body (uevent), or "" if absent. */
void nx_uevent_value(const char *uevent, const char *key, char *buf, size_t size);

/* Replaces control characters of a string in place with '?'. */
void nx_clean(char *s);

/* Reads a decimal integer attribute. NX_ERR_PARSE if it is not one. */
nx_status nx_read_attr_ll(long long *out, const char *fmt, ...) NX_PRINTF(2, 3);

/* Reads a hexadecimal attribute such as "0x8086". */
nx_status nx_read_attr_hex(unsigned long *out, const char *fmt, ...) NX_PRINTF(2, 3);

/* Sorted directory listing without "." and "..". */
typedef struct {
    char **names;
    size_t count;
} nx_dirlist;

nx_status nx_list_dir(nx_dirlist *out, const char *fmt, ...) NX_PRINTF(2, 3);
void nx_dirlist_free(nx_dirlist *list);

/*
 * fgets() that never splits a long line: the part of a line that does not fit
 * is discarded, so its tail cannot be mistaken for a new line ("key: value").
 * Returns NULL at end of file or on error (check ferror).
 */
char *nx_fgets_line(char *buf, size_t size, FILE *f);

/* Small string helpers shared by the core modules. */
char *nx_strdup(const char *s);
/* Copies at most size - 1 bytes and always terminates (when size > 0). */
void nx_strlcpy(char *dst, const char *src, size_t size);
/* Trims leading and trailing whitespace in place; returns the new start. */
char *nx_trim(char *s);
/* Returns 1 if s starts with prefix. */
int nx_starts_with(const char *s, const char *prefix);

#endif /* NEXORA_SYSFS_H */
