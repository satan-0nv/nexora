/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "nexora/system.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nexora/sysfs.h"

/* Removes shell-style quoting: "a \"b\"" -> a "b", 'x' -> x. */
static void unquote(const char *in, char *out, size_t size)
{
    size_t n = 0;
    char quote = 0;

    if (size == 0)
        return;
    if (*in == '"' || *in == '\'')
        quote = *in++;
    for (; *in && n + 1 < size; in++) {
        if (quote && *in == quote)
            break;
        if (quote == '"' && *in == '\\' && in[1] != '\0')
            in++;
        out[n++] = *in;
    }
    out[n] = '\0';
}

nx_status nx_os_release_get(const char *path, const char *key, char *buf, size_t size)
{
    char line[512];
    size_t key_len;
    nx_status st = NX_ERR_NOT_FOUND;
    FILE *f;

    if (!path || !key || !buf || size == 0)
        return NX_ERR_INVALID;
    buf[0] = '\0';
    key_len = strlen(key);
    f = fopen(path, "r");
    if (!f)
        return nx_status_from_errno(errno);

    while (nx_fgets_line(line, sizeof(line), f)) {
        char *value;

        if (strncmp(line, key, key_len) != 0 || line[key_len] != '=')
            continue;
        value = nx_trim(line + key_len + 1);
        unquote(value, buf, size);
        nx_clean(buf);
        st = NX_OK;
        break;
    }
    fclose(f);
    return st;
}

static void read_os_release(nx_system_info *out)
{
    static const char *const candidates[] = {"/etc/os-release", "/usr/lib/os-release"};

    for (size_t i = 0; i < sizeof(candidates) / sizeof(candidates[0]); i++) {
        char path[1024];

        if (nx_path(path, sizeof(path), "%s", candidates[i]) != NX_OK)
            continue;
        if (nx_os_release_get(path, "PRETTY_NAME", out->os_name, sizeof(out->os_name)) ==
            NX_ERR_NOT_FOUND) {
            FILE *probe = fopen(path, "r");

            if (!probe)
                continue; /* file missing: try the next one */
            fclose(probe);
        }
        nx_os_release_get(path, "ID", out->os_id, sizeof(out->os_id));
        if (!out->os_name[0])
            nx_os_release_get(path, "NAME", out->os_name, sizeof(out->os_name));
        return;
    }
}

static long long read_uptime(void)
{
    char text[64];
    char *end;
    double seconds;

    if (nx_read_attr(text, sizeof(text), "/proc/uptime") != NX_OK)
        return -1;
    errno = 0;
    seconds = strtod(text, &end);
    /* Also rejects NaN; avoids undefined double -> integer conversion. */
    if (errno != 0 || end == text || !(seconds >= 0.0 && seconds <= 1e12))
        return -1;
    return (long long)seconds;
}

nx_status nx_system_info_collect(nx_system_info *out)
{
    long long chassis;

    if (!out)
        return NX_ERR_INVALID;
    memset(out, 0, sizeof(*out));
    out->uptime_s = -1;
    out->chassis_type = -1;

    read_os_release(out);
    nx_read_attr(out->kernel, sizeof(out->kernel), "/proc/sys/kernel/osrelease");
    nx_read_attr(out->hostname, sizeof(out->hostname), "/proc/sys/kernel/hostname");
    out->uptime_s = read_uptime();

    /* DMI is world-readable for these fields; serial numbers are not read. */
    nx_read_attr(out->sys_vendor, sizeof(out->sys_vendor), "/sys/class/dmi/id/sys_vendor");
    nx_read_attr(out->product_name, sizeof(out->product_name), "/sys/class/dmi/id/product_name");
    if (!out->product_name[0]) /* ARM / RISC-V boards have no DMI: use the device tree */
        nx_read_attr(out->product_name, sizeof(out->product_name),
                     "/sys/firmware/devicetree/base/model");
    if (nx_read_attr_ll(&chassis, "/sys/class/dmi/id/chassis_type") == NX_OK && chassis >= 0 &&
        chassis < 256)
        out->chassis_type = (int)chassis;
    return NX_OK;
}

/* SMBIOS 3.x, table 17. */
static const char *const chassis_names[] = {
    [1] = "Other",       [2] = "Unknown",       [3] = "Desktop",
    [4] = "Low Profile Desktop",                [5] = "Pizza Box",
    [6] = "Mini Tower",  [7] = "Tower",         [8] = "Portable",
    [9] = "Laptop",      [10] = "Notebook",     [11] = "Hand Held",
    [12] = "Docking Station",                   [13] = "All in One",
    [14] = "Sub Notebook",                      [15] = "Space-saving",
    [16] = "Lunch Box",  [17] = "Main Server Chassis",
    [18] = "Expansion Chassis",                 [19] = "SubChassis",
    [20] = "Bus Expansion Chassis",             [21] = "Peripheral Chassis",
    [22] = "RAID Chassis",                      [23] = "Rack Mount Chassis",
    [24] = "Sealed-case PC",                    [25] = "Multi-system chassis",
    [26] = "Compact PCI", [27] = "Advanced TCA", [28] = "Blade",
    [29] = "Blade Enclosure",                   [30] = "Tablet",
    [31] = "Convertible", [32] = "Detachable",  [33] = "IoT Gateway",
    [34] = "Embedded PC", [35] = "Mini PC",     [36] = "Stick PC",
};

const char *nx_chassis_name(int chassis_type)
{
    if (chassis_type > 0 && (size_t)chassis_type < sizeof(chassis_names) / sizeof(chassis_names[0]) &&
        chassis_names[chassis_type])
        return chassis_names[chassis_type];
    return "Unknown";
}

int nx_chassis_is_portable(int chassis_type)
{
    switch (chassis_type) {
    case 8:  /* Portable */
    case 9:  /* Laptop */
    case 10: /* Notebook */
    case 11: /* Hand Held */
    case 14: /* Sub Notebook */
    case 30: /* Tablet */
    case 31: /* Convertible */
    case 32: /* Detachable */
        return 1;
    default:
        return 0;
    }
}
