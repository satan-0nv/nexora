/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef NEXORA_HARDWARE_H
#define NEXORA_HARDWARE_H

/*
 * NEXORA Hardware Detection.
 *
 * Everything here reads world-readable kernel interfaces (/proc, /sys) and
 * the pci.ids database, so it works without root. Values that the machine
 * does not expose are reported as unknown (-1 or an empty string) instead of
 * failing the whole detection.
 */

#include <stddef.h>

#include "nexora/errors.h"

/* ---------------------------------------------------------------- CPU --- */

typedef struct {
    char vendor[64];
    char model[128];
    unsigned logical_cpus;   /* threads seen by the kernel */
    unsigned physical_cores; /* distinct (package, core) pairs */
    unsigned packages;       /* sockets */
    long long min_freq_khz;  /* -1 when cpufreq is not available */
    long long max_freq_khz;
    char scaling_driver[32]; /* "" when cpufreq is not available */
    char governor[32];
} nx_cpu_info;

nx_status nx_cpu_detect(nx_cpu_info *out);

/* ------------------------------------------------------------- Memory --- */

typedef struct {
    unsigned long long total_kib;
    unsigned long long available_kib;
    unsigned long long swap_total_kib;
    unsigned long long swap_free_kib;
} nx_memory_info;

nx_status nx_memory_detect(nx_memory_info *out);

/* ---------------------------------------------------------------- PCI --- */

typedef struct {
    char slot[32];          /* e.g. "0000:00:02.0" */
    unsigned vendor_id;
    unsigned device_id;
    unsigned class_code;    /* 24-bit: class, subclass, prog-if */
    char vendor_name[128];  /* from pci.ids, "" if unknown */
    char device_name[160];
    char driver[32];        /* bound kernel driver, "" if none */
} nx_pci_device;

typedef struct {
    nx_pci_device *items;
    size_t count;
} nx_pci_list;

/* Lists /sys/bus/pci/devices. An absent PCI bus gives an empty list. */
nx_status nx_pci_scan(nx_pci_list *out);
void nx_pci_list_free(nx_pci_list *list);

/* Name of the base class (top byte of class_code), never NULL. */
const char *nx_pci_class_name(unsigned class_code);

/*
 * Looks up names in a pci.ids file (path used as given, not rooted).
 * Names that are not found are left as "". NX_ERR_NOT_FOUND if the file
 * cannot be opened.
 */
nx_status nx_pci_ids_lookup(const char *ids_path, unsigned vendor_id, unsigned device_id,
                            char *vendor_name, size_t vendor_size,
                            char *device_name, size_t device_size);

/* Fills vendor_name/device_name of every device from the system database. */
nx_status nx_pci_list_resolve_names(nx_pci_list *list);

/* ---------------------------------------------------------------- GPU --- */

typedef struct {
    nx_pci_device pci; /* for platform GPUs only slot "platform" and driver are set */
    int is_pci;        /* 0 for SoC / device-tree GPUs (Mali, V3D, Adreno, ...) */
    int boot_vga;      /* 1 primary display adapter, 0 not, -1 unknown */
    char drm_card[16]; /* "card0", "" if no DRM node */
} nx_gpu;

typedef struct {
    nx_gpu *items;
    size_t count;
} nx_gpu_list;

/* Display controllers (PCI class 0x03) of an already scanned PCI list. */
nx_status nx_gpu_from_pci(const nx_pci_list *pci, nx_gpu_list *out);
/*
 * Adds GPUs that are not on the PCI bus (ARM/RISC-V SoCs): DRM cards whose
 * device is not a PCI function. Safe to call when /sys/class/drm is absent.
 */
nx_status nx_gpu_add_platform(nx_gpu_list *list);
void nx_gpu_list_free(nx_gpu_list *list);

/* ------------------------------------------------------- Power supply --- */

typedef enum {
    NX_BAT_UNKNOWN = 0,
    NX_BAT_CHARGING,
    NX_BAT_DISCHARGING,
    NX_BAT_NOT_CHARGING,
    NX_BAT_FULL,
} nx_battery_status;

typedef struct {
    char name[32];          /* "BAT0" */
    char manufacturer[64];
    char model[64];
    char technology[32];
    nx_battery_status status;
    int capacity_pct;       /* -1 unknown */
    long long energy_now_uwh;    /* -1 unknown */
    long long energy_full_uwh;
    long long energy_design_uwh;
    long long power_now_uw;
    int cycle_count;        /* -1 unknown */
} nx_battery;

typedef struct {
    nx_battery *batteries;
    size_t battery_count;
    unsigned ac_adapters; /* number of "Mains" supplies */
    int ac_online;        /* 1 on mains, 0 on battery, -1 no mains supply known */
} nx_power_supply_info;

/* System batteries only: peripheral batteries (scope "Device") are skipped. */
nx_status nx_power_supply_scan(nx_power_supply_info *out);
void nx_power_supply_free(nx_power_supply_info *info);
const char *nx_battery_status_name(nx_battery_status status);
/* Health in percent (full / design), -1 when unknown. */
int nx_battery_health_pct(const nx_battery *bat);

/* ----------------------------------------------------------- Report ----- */

typedef struct {
    nx_cpu_info cpu;
    nx_status cpu_status;
    nx_memory_info memory;
    nx_status memory_status;
    nx_pci_list pci;
    nx_status pci_status;
    nx_gpu_list gpus;
    nx_power_supply_info power;
    nx_status power_status;
} nx_hardware_report;

/*
 * Runs every detector. A detector that fails leaves its status set and the
 * others still run. Returns NX_ERR_NOMEM only on allocation failure,
 * NX_OK otherwise. Free with nx_hardware_report_free().
 */
nx_status nx_hardware_detect(nx_hardware_report *report);
void nx_hardware_report_free(nx_hardware_report *report);

#endif /* NEXORA_HARDWARE_H */
