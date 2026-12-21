/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef NEXORA_SYSTEM_H
#define NEXORA_SYSTEM_H

#include <stddef.h>

#include "nexora/errors.h"

typedef struct {
    char os_name[128];      /* PRETTY_NAME from os-release */
    char os_id[32];         /* ID from os-release */
    char kernel[128];       /* /proc/sys/kernel/osrelease */
    char hostname[64];
    long long uptime_s;     /* -1 unknown */
    char sys_vendor[64];    /* DMI, "" when not exposed (VMs, ARM boards) */
    char product_name[128];
    int chassis_type;       /* SMBIOS chassis type, -1 unknown */
} nx_system_info;

/* Best effort: missing fields stay unknown. Always returns NX_OK on valid input. */
nx_status nx_system_info_collect(nx_system_info *out);

/*
 * Parses one os-release file (path used as given) and copies the value of
 * key (e.g. "PRETTY_NAME") into buf, with quotes and escapes removed.
 */
nx_status nx_os_release_get(const char *path, const char *key, char *buf, size_t size);

/* SMBIOS chassis names ("Laptop", "Desktop", ...), "Unknown" otherwise. */
const char *nx_chassis_name(int chassis_type);
/* 1 for laptops, notebooks, convertibles, tablets... */
int nx_chassis_is_portable(int chassis_type);

#endif /* NEXORA_SYSTEM_H */
