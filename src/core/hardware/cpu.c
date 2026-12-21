/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "nexora/hardware.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nexora/sysfs.h"

typedef struct {
    long long package;
    long long core;
} topo_pair;

static int is_cpu_dir(const char *name)
{
    if (!nx_starts_with(name, "cpu") || !name[3])
        return 0;
    for (const char *p = name + 3; *p; p++) {
        if (!isdigit((unsigned char)*p))
            return 0;
    }
    return 1;
}

/* Splits "key<tabs>: value" in place. Returns 0 if the line has no colon. */
static int split_cpuinfo_line(char *line, char **key, char **value)
{
    char *colon = strchr(line, ':');

    if (!colon)
        return 0;
    *colon = '\0';
    *key = nx_trim(line);
    *value = nx_trim(colon + 1);
    return 1;
}

static nx_status parse_cpuinfo(nx_cpu_info *out)
{
    char path[1024];
    char line[512];
    char board[128] = "";   /* "Hardware" / "Model": ARM boards and SoCs */
    char fallback[128] = ""; /* RISC-V "uarch" */
    FILE *f;
    nx_status st = nx_path(path, sizeof(path), "/proc/cpuinfo");

    if (st != NX_OK)
        return st;
    f = fopen(path, "r");
    if (!f)
        return nx_status_from_errno(errno);

    while (nx_fgets_line(line, sizeof(line), f)) {
        char *key, *value;

        if (!split_cpuinfo_line(line, &key, &value))
            continue;
        /* x86/ARM/RISC-V: "processor : N"; s390x: "processor N: version = ..." */
        if (strcmp(key, "processor") == 0 ||
            (nx_starts_with(key, "processor ") && isdigit((unsigned char)key[10]))) {
            out->logical_cpus++;
        } else if (strcmp(key, "vendor_id") == 0 && !out->vendor[0]) {
            nx_strlcpy(out->vendor, value, sizeof(out->vendor));
        } else if ((strcmp(key, "model name") == 0 ||  /* x86, some ARM */
                    strcmp(key, "cpu model") == 0 ||   /* MIPS */
                    strcmp(key, "cpu") == 0) &&        /* PowerPC, SPARC */
                   !out->model[0]) {
            nx_strlcpy(out->model, value, sizeof(out->model));
        } else if ((strcmp(key, "Model") == 0 || strcmp(key, "Hardware") == 0) && !board[0]) {
            /* Many ARM kernels only name the board or the SoC. */
            nx_strlcpy(board, value, sizeof(board));
        } else if (strcmp(key, "uarch") == 0 && !fallback[0]) {
            nx_strlcpy(fallback, value, sizeof(fallback));
        }
    }
    if (ferror(f)) {
        fclose(f);
        return NX_ERR_IO;
    }
    fclose(f);

    if (!out->model[0]) {
        /* The device tree names the board precisely; /proc/cpuinfo may not. */
        char dt[128];

        if (nx_read_attr(dt, sizeof(dt), "/sys/firmware/devicetree/base/model") == NX_OK && dt[0])
            nx_strlcpy(out->model, dt, sizeof(out->model));
        else if (board[0])
            nx_strlcpy(out->model, board, sizeof(out->model));
        else if (fallback[0])
            nx_strlcpy(out->model, fallback, sizeof(out->model));
    }
    /* /proc/cpuinfo text is displayed to users: no terminal escapes. */
    nx_clean(out->vendor);
    nx_clean(out->model);

    if (out->logical_cpus == 0) {
        /* An unknown cpuinfo layout: count the CPUs the kernel exposes instead. */
        nx_dirlist dirs;

        if (nx_list_dir(&dirs, "/sys/devices/system/cpu") == NX_OK) {
            for (size_t i = 0; i < dirs.count; i++) {
                if (is_cpu_dir(dirs.names[i]))
                    out->logical_cpus++;
            }
            nx_dirlist_free(&dirs);
        }
    }
    return out->logical_cpus > 0 ? NX_OK : NX_ERR_PARSE;
}

static int contains_pair(const topo_pair *pairs, size_t count, topo_pair p, int compare_core)
{
    for (size_t i = 0; i < count; i++) {
        if (pairs[i].package == p.package && (!compare_core || pairs[i].core == p.core))
            return 1;
    }
    return 0;
}

/* Counts cores and packages from /sys/devices/system/cpu/cpuN/topology. */
static nx_status count_topology(nx_cpu_info *out)
{
    nx_dirlist dirs;
    topo_pair *cores = NULL, *packages = NULL;
    size_t core_count = 0, package_count = 0;
    nx_status st = nx_list_dir(&dirs, "/sys/devices/system/cpu");

    if (st != NX_OK)
        return st;
    if (dirs.count > 0) {
        cores = calloc(dirs.count, sizeof(*cores));
        packages = calloc(dirs.count, sizeof(*packages));
        if (!cores || !packages) {
            st = NX_ERR_NOMEM;
            goto out;
        }
    }

    for (size_t i = 0; i < dirs.count; i++) {
        topo_pair p;

        if (!is_cpu_dir(dirs.names[i]))
            continue;
        if (nx_read_attr_ll(&p.package, "/sys/devices/system/cpu/%s/topology/physical_package_id",
                            dirs.names[i]) != NX_OK ||
            nx_read_attr_ll(&p.core, "/sys/devices/system/cpu/%s/topology/core_id",
                            dirs.names[i]) != NX_OK)
            continue; /* offline or no topology information */
        if (p.package < 0 || p.core < 0)
            continue; /* the kernel reports -1 when the topology is unknown */
        if (!contains_pair(cores, core_count, p, 1))
            cores[core_count++] = p;
        if (!contains_pair(packages, package_count, p, 0))
            packages[package_count++] = p;
    }

    if (core_count == 0) {
        st = NX_ERR_NOT_FOUND;
    } else {
        out->physical_cores = (unsigned)core_count;
        out->packages = (unsigned)package_count;
    }
out:
    free(cores);
    free(packages);
    nx_dirlist_free(&dirs);
    return st;
}

static void read_cpufreq(nx_cpu_info *out)
{
    long long value;

    if (nx_read_attr_ll(&value, "/sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_min_freq") == NX_OK)
        out->min_freq_khz = value;
    if (nx_read_attr_ll(&value, "/sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_max_freq") == NX_OK)
        out->max_freq_khz = value;
    nx_read_attr(out->scaling_driver, sizeof(out->scaling_driver),
                 "/sys/devices/system/cpu/cpu0/cpufreq/scaling_driver");
    nx_read_attr(out->governor, sizeof(out->governor),
                 "/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor");
}

nx_status nx_cpu_detect(nx_cpu_info *out)
{
    nx_status st;

    if (!out)
        return NX_ERR_INVALID;
    memset(out, 0, sizeof(*out));
    out->min_freq_khz = -1;
    out->max_freq_khz = -1;

    st = parse_cpuinfo(out);
    if (st != NX_OK)
        return st;

    st = count_topology(out);
    if (st == NX_ERR_NOMEM)
        return st;
    if (st != NX_OK) {
        nx_debug("no CPU topology in sysfs (%s), counting threads as cores", nx_strerror(st));
        out->physical_cores = out->logical_cpus;
        out->packages = 1;
    }

    read_cpufreq(out);
    return NX_OK;
}
