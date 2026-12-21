/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include <string.h>

#include "cli.h"
#include "nexora/hardware.h"
#include "nexora/logger.h"
#include "nexora/system.h"

static void print_kib(unsigned long long kib)
{
    printf("%.1f GiB", (double)kib / (1024.0 * 1024.0));
}

static void print_freq(long long khz)
{
    if (khz < 0)
        fputs("unknown", stdout);
    else
        printf("%.2f GHz", (double)khz / 1000000.0);
}

static const char *pci_label(const char *name, char *fallback, size_t size, unsigned id)
{
    if (name[0])
        return name;
    snprintf(fallback, size, "%04x", id);
    return fallback;
}

static void print_text(const nx_hardware_report *r)
{
    char a[16], b[16];

    puts("CPU");
    if (r->cpu_status == NX_OK) {
        printf("  Model:     %s\n", r->cpu.model[0] ? r->cpu.model : "unknown");
        printf("  Cores:     %u cores, %u threads, %u package(s)\n", r->cpu.physical_cores,
               r->cpu.logical_cpus, r->cpu.packages);
        if (r->cpu.scaling_driver[0]) {
            fputs("  Frequency: ", stdout);
            print_freq(r->cpu.min_freq_khz);
            fputs(" - ", stdout);
            print_freq(r->cpu.max_freq_khz);
            printf(" (%s, governor %s)\n", r->cpu.scaling_driver,
                   r->cpu.governor[0] ? r->cpu.governor : "?");
        }
    } else {
        printf("  %s\n", nx_strerror(r->cpu_status));
    }

    puts("Memory");
    if (r->memory_status == NX_OK) {
        fputs("  RAM:       ", stdout);
        print_kib(r->memory.total_kib);
        fputs(" total, ", stdout);
        print_kib(r->memory.available_kib);
        puts(" available");
        if (r->memory.swap_total_kib) {
            fputs("  Swap:      ", stdout);
            print_kib(r->memory.swap_total_kib);
            puts(" total");
        }
    } else {
        printf("  %s\n", nx_strerror(r->memory_status));
    }

    puts("GPU");
    if (r->gpus.count == 0)
        puts("  none detected");
    for (size_t i = 0; i < r->gpus.count; i++) {
        const nx_gpu *g = &r->gpus.items[i];

        if (!g->is_pci) {
            printf("  %s GPU%s%s (%s)\n", g->pci.slot, g->pci.driver[0] ? ", driver " : "",
                   g->pci.driver, g->drm_card);
            continue;
        }
        printf("  %s %s %s [%04x:%04x]%s%s\n", g->pci.slot,
               pci_label(g->pci.vendor_name, a, sizeof(a), g->pci.vendor_id),
               pci_label(g->pci.device_name, b, sizeof(b), g->pci.device_id), g->pci.vendor_id,
               g->pci.device_id, g->pci.driver[0] ? " driver " : "", g->pci.driver);
        if (g->boot_vga == 1)
            puts("    primary display adapter");
    }

    puts("Power");
    if (r->power_status != NX_OK) {
        printf("  %s\n", nx_strerror(r->power_status));
    } else {
        if (r->power.ac_online == 1)
            puts("  AC adapter: online");
        else if (r->power.ac_online == 0)
            puts("  AC adapter: offline");
        else
            puts("  AC adapter: none reported");
        if (r->power.battery_count == 0)
            puts("  Battery:    none");
        for (size_t i = 0; i < r->power.battery_count; i++) {
            const nx_battery *bat = &r->power.batteries[i];
            int health = nx_battery_health_pct(bat);

            printf("  %s:       ", bat->name);
            if (bat->capacity_pct >= 0)
                printf("%d%%, ", bat->capacity_pct);
            fputs(nx_battery_status_name(bat->status), stdout);
            if (health >= 0)
                printf(", health %d%%", health);
            if (bat->cycle_count >= 0)
                printf(", %d cycles", bat->cycle_count);
            putchar('\n');
        }
    }

    printf("PCI devices (%zu)\n", r->pci.count);
    for (size_t i = 0; i < r->pci.count; i++) {
        const nx_pci_device *d = &r->pci.items[i];

        printf("  %s %-28s %s %s\n", d->slot, nx_pci_class_name(d->class_code),
               pci_label(d->vendor_name, a, sizeof(a), d->vendor_id),
               pci_label(d->device_name, b, sizeof(b), d->device_id));
    }
}

static void json_key(const char *key)
{
    cli_json_string(key);
    putchar(':');
}

static void print_json(const nx_hardware_report *r)
{
    fputs("{", stdout);
    json_key("cpu");
    if (r->cpu_status == NX_OK) {
        fputs("{\"model\":", stdout);
        cli_json_string(r->cpu.model);
        fputs(",\"vendor\":", stdout);
        cli_json_string(r->cpu.vendor);
        printf(",\"cores\":%u,\"threads\":%u,\"packages\":%u,\"min_freq_khz\":%lld,"
               "\"max_freq_khz\":%lld,\"scaling_driver\":",
               r->cpu.physical_cores, r->cpu.logical_cpus, r->cpu.packages, r->cpu.min_freq_khz,
               r->cpu.max_freq_khz);
        cli_json_string(r->cpu.scaling_driver);
        fputs(",\"governor\":", stdout);
        cli_json_string(r->cpu.governor);
        putchar('}');
    } else {
        fputs("null", stdout);
    }

    fputs(",", stdout);
    json_key("memory");
    if (r->memory_status == NX_OK)
        printf("{\"total_kib\":%llu,\"available_kib\":%llu,\"swap_total_kib\":%llu,"
               "\"swap_free_kib\":%llu}",
               r->memory.total_kib, r->memory.available_kib, r->memory.swap_total_kib,
               r->memory.swap_free_kib);
    else
        fputs("null", stdout);

    fputs(",\"gpus\":[", stdout);
    for (size_t i = 0; i < r->gpus.count; i++) {
        const nx_gpu *g = &r->gpus.items[i];

        printf("%s{\"slot\":", i ? "," : "");
        cli_json_string(g->pci.slot);
        printf(",\"pci\":%s,\"vendor_id\":\"%04x\",\"device_id\":\"%04x\",\"vendor\":",
               g->is_pci ? "true" : "false", g->pci.vendor_id, g->pci.device_id);
        cli_json_string(g->pci.vendor_name);
        fputs(",\"name\":", stdout);
        cli_json_string(g->pci.device_name);
        fputs(",\"driver\":", stdout);
        cli_json_string(g->pci.driver);
        printf(",\"boot_vga\":%d}", g->boot_vga);
    }

    fputs("],\"pci\":[", stdout);
    for (size_t i = 0; i < r->pci.count; i++) {
        const nx_pci_device *d = &r->pci.items[i];

        printf("%s{\"slot\":", i ? "," : "");
        cli_json_string(d->slot);
        printf(",\"vendor_id\":\"%04x\",\"device_id\":\"%04x\",\"class\":\"%06x\",\"class_name\":",
               d->vendor_id, d->device_id, d->class_code);
        cli_json_string(nx_pci_class_name(d->class_code));
        fputs(",\"driver\":", stdout);
        cli_json_string(d->driver);
        putchar('}');
    }

    fputs("],\"power\":", stdout);
    if (r->power_status == NX_OK) {
        printf("{\"ac_online\":%d,\"batteries\":[", r->power.ac_online);
        for (size_t i = 0; i < r->power.battery_count; i++) {
            const nx_battery *bat = &r->power.batteries[i];

            printf("%s{\"name\":", i ? "," : "");
            cli_json_string(bat->name);
            fputs(",\"status\":", stdout);
            cli_json_string(nx_battery_status_name(bat->status));
            printf(",\"capacity_pct\":%d,\"health_pct\":%d,\"cycles\":%d}", bat->capacity_pct,
                   nx_battery_health_pct(bat), bat->cycle_count);
        }
        fputs("]}", stdout);
    } else {
        fputs("null", stdout);
    }
    puts("}");
}

int cmd_hardware(int argc, char **argv)
{
    nx_hardware_report report;
    int json = 0;
    nx_status st;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--json") == 0) {
            json = 1;
        } else {
            fprintf(stderr, "nexora hardware: unknown option '%s'\n", argv[i]);
            return 2;
        }
    }
    st = nx_hardware_detect(&report);
    if (st != NX_OK) {
        nx_error("hardware detection failed: %s", nx_strerror(st));
        return 1;
    }
    if (json)
        print_json(&report);
    else
        print_text(&report);
    nx_hardware_report_free(&report);
    return 0;
}

int cmd_system(int argc, char **argv)
{
    nx_system_info info;
    int json = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--json") == 0) {
            json = 1;
        } else {
            fprintf(stderr, "nexora system: unknown option '%s'\n", argv[i]);
            return 2;
        }
    }
    nx_system_info_collect(&info);
    if (json) {
        fputs("{\"os\":", stdout);
        cli_json_string(info.os_name);
        fputs(",\"kernel\":", stdout);
        cli_json_string(info.kernel);
        fputs(",\"hostname\":", stdout);
        cli_json_string(info.hostname);
        fputs(",\"vendor\":", stdout);
        cli_json_string(info.sys_vendor);
        fputs(",\"product\":", stdout);
        cli_json_string(info.product_name);
        printf(",\"chassis\":\"%s\",\"portable\":%s,\"uptime_s\":%lld}\n",
               nx_chassis_name(info.chassis_type),
               nx_chassis_is_portable(info.chassis_type) ? "true" : "false", info.uptime_s);
    } else {
        printf("OS:       %s\n", info.os_name[0] ? info.os_name : "unknown");
        printf("Kernel:   %s\n", info.kernel[0] ? info.kernel : "unknown");
        printf("Hostname: %s\n", info.hostname[0] ? info.hostname : "unknown");
        if (info.product_name[0])
            printf("Machine:  %s %s (%s)\n", info.sys_vendor, info.product_name,
                   nx_chassis_name(info.chassis_type));
        if (info.uptime_s >= 0)
            printf("Uptime:   %lldh %02lldm\n", info.uptime_s / 3600, (info.uptime_s / 60) % 60);
    }
    return 0;
}
