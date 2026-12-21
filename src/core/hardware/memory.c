/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "nexora/hardware.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nexora/sysfs.h"

enum {
    SEEN_TOTAL = 1 << 0,
    SEEN_AVAILABLE = 1 << 1,
    SEEN_FREE = 1 << 2,
};

/* Parses "   16314096 kB" into KiB. */
static int parse_kib(const char *text, unsigned long long *out)
{
    char *end;
    unsigned long long value;

    while (*text == ' ' || *text == '\t')
        text++;
    if (*text < '0' || *text > '9')
        return -1;
    errno = 0;
    value = strtoull(text, &end, 10);
    if (errno != 0)
        return -1;
    while (*end == ' ' || *end == '\t')
        end++;
    if (*end != '\0' && strncmp(end, "kB", 2) != 0)
        return -1;
    *out = value;
    return 0;
}

nx_status nx_memory_detect(nx_memory_info *out)
{
    char path[1024];
    char line[256];
    unsigned long long mem_free = 0;
    unsigned seen = 0;
    FILE *f;
    nx_status st;

    if (!out)
        return NX_ERR_INVALID;
    memset(out, 0, sizeof(*out));

    st = nx_path(path, sizeof(path), "/proc/meminfo");
    if (st != NX_OK)
        return st;
    f = fopen(path, "r");
    if (!f)
        return nx_status_from_errno(errno);

    while (nx_fgets_line(line, sizeof(line), f)) {
        char *colon = strchr(line, ':');
        unsigned long long value;

        if (!colon)
            continue;
        *colon = '\0';
        colon[strcspn(colon + 1, "\r\n") + 1] = '\0';
        if (parse_kib(colon + 1, &value) != 0)
            continue;
        if (strcmp(line, "MemTotal") == 0) {
            out->total_kib = value;
            seen |= SEEN_TOTAL;
        } else if (strcmp(line, "MemAvailable") == 0) {
            out->available_kib = value;
            seen |= SEEN_AVAILABLE;
        } else if (strcmp(line, "MemFree") == 0) {
            mem_free = value;
            seen |= SEEN_FREE;
        } else if (strcmp(line, "SwapTotal") == 0) {
            out->swap_total_kib = value;
        } else if (strcmp(line, "SwapFree") == 0) {
            out->swap_free_kib = value;
        }
    }
    if (ferror(f)) {
        fclose(f);
        return NX_ERR_IO;
    }
    fclose(f);

    if (!(seen & SEEN_TOTAL))
        return NX_ERR_PARSE;
    /* Kernels older than 3.14 have no MemAvailable. */
    if (!(seen & SEEN_AVAILABLE) && (seen & SEEN_FREE))
        out->available_kib = mem_free;
    return NX_OK;
}
