/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Hostile inputs: nothing here may crash, overflow, or let control
 * characters through. Meaningful mainly under ASan/UBSan (see CI).
 */
#include <limits.h>

#include "nexora/hardware.h"
#include "nexora/system.h"
#include "nx_test.h"

static int has_control(const char *s)
{
    for (; *s; s++) {
        if ((unsigned char)*s < 0x20 || *s == 0x7f)
            return 1;
    }
    return 0;
}

static void test_cpu_memory(void)
{
    nx_cpu_info cpu;
    nx_memory_info mem;

    nx_test_use_fixture("hostile");
    /* The 2 MiB line must neither overflow a buffer nor be parsed as extra CPUs. */
    CHECK_INT(nx_cpu_detect(&cpu), NX_OK);
    CHECK_INT(cpu.logical_cpus, 1);
    CHECK(!has_control(cpu.model));
    CHECK(!has_control(cpu.vendor));
    CHECK(!has_control(cpu.scaling_driver));
    CHECK_INT(cpu.min_freq_khz, -1);          /* "garbage" */
    CHECK_INT(cpu.physical_cores, 1);         /* bad topology: threads as cores */

    /* 99999999999999999999999 kB overflows: rejected, not wrapped. */
    CHECK_INT(nx_memory_detect(&mem), NX_ERR_PARSE);
}

static void test_system(void)
{
    nx_system_info info;

    nx_test_use_fixture("hostile");
    CHECK_INT(nx_system_info_collect(&info), NX_OK);
    CHECK(!has_control(info.hostname));
    CHECK(strchr(info.hostname, '\n') == NULL);       /* no forged second line */
    CHECK(strstr(info.hostname, "SECOND") == NULL);
    CHECK(!has_control(info.os_name));
    CHECK(!has_control(info.sys_vendor));
    CHECK_INT(info.uptime_s, -1);                      /* 1e999 */
    CHECK_INT(info.chassis_type, -1);                  /* out of range */
}

static void test_battery(void)
{
    nx_power_supply_info ps;

    nx_test_use_fixture("hostile");
    CHECK_INT(nx_power_supply_scan(&ps), NX_OK);
    CHECK_INT(ps.battery_count, 1);
    CHECK_INT(ps.ac_adapters, 1);
    CHECK_INT(ps.ac_online, 0);                        /* unparsable "online" */
    if (ps.battery_count == 1) {
        const nx_battery *b = &ps.batteries[0];

        /* INT64_MAX-sized values are out of the believable range: unknown. */
        CHECK_INT(b->energy_now_uwh, -1);
        CHECK_INT(b->energy_full_uwh, -1);
        CHECK_INT(b->power_now_uw, -1);
        CHECK_INT(b->cycle_count, -1);                 /* > INT_MAX */
        CHECK(b->capacity_pct >= -1 && b->capacity_pct <= 100);
        CHECK_INT(nx_battery_health_pct(b), -1);
    }
    nx_power_supply_free(&ps);
}

static void test_pci(void)
{
    nx_pci_list pci;
    nx_gpu_list gpus;

    nx_test_use_fixture("hostile");
    CHECK_INT(nx_pci_scan(&pci), NX_OK);
    /* 0xzzzz and 0x-1 vendors (and devices without class files) are skipped. */
    CHECK_INT(pci.count, 1);
    if (pci.count == 1) {
        CHECK_INT(pci.items[0].vendor_id, 0x8086);
        CHECK(!has_control(pci.items[0].driver));
        CHECK_STR(pci.items[0].driver, "?[2Jdrv");
    }
    CHECK_INT(nx_pci_list_resolve_names(&pci), NX_OK);
    if (pci.count == 1) {
        CHECK(!has_control(pci.items[0].vendor_name));
        CHECK(!has_control(pci.items[0].device_name));
    }
    CHECK_INT(nx_gpu_from_pci(&pci, &gpus), NX_OK);
    CHECK_INT(gpus.count, 1);
    nx_gpu_list_free(&gpus);
    nx_pci_list_free(&pci);
}

static void test_pci_ids_giant_line(void)
{
    char vendor[64], device[96];
    char path[1024];

    snprintf(path, sizeof(path), "%s/hostile/usr/share/hwdata/pci.ids", nx_test_fixtures_root);
    CHECK_INT(nx_pci_ids_lookup(path, 0x8086, 0x0001, vendor, sizeof(vendor), device,
                                sizeof(device)), NX_OK);
    CHECK(!has_control(vendor));
    CHECK(!has_control(device));
    CHECK_STR(vendor, "Intel?[2J Corp");

    /* An entry after a 3 MiB line is still found: the line was skipped as a whole. */
    CHECK_INT(nx_pci_ids_lookup(path, 0x9999, 0x0001, vendor, sizeof(vendor), device,
                                sizeof(device)), NX_OK);
    CHECK_STR(device, "after long line");
}

static void test_clean_and_attr_helpers(void)
{
    char text[] = "a\033[2Jb\tc\x7f" "d";
    char buf[64];

    nx_clean(text);
    CHECK_STR(text, "a?[2Jb?c?d");
    nx_clean(NULL); /* must not crash */

    nx_test_use_fixture("hostile");
    CHECK_INT(nx_read_attr(buf, sizeof(buf), "/proc/sys/kernel/hostname"), NX_OK);
    CHECK(strchr(buf, '\n') == NULL);
    CHECK_INT(nx_read_attr_multi(buf, sizeof(buf), "/proc/sys/kernel/hostname"), NX_OK);
    CHECK(strchr(buf, '\n') != NULL); /* multi keeps lines, still without escapes */
    CHECK(strchr(buf, '\033') == NULL);
}

int main(int argc, char **argv)
{
    int rc = nx_test_init(argc, argv);

    if (rc)
        return rc;
    test_cpu_memory();
    test_system();
    test_battery();
    test_pci();
    test_pci_ids_giant_line();
    test_clean_and_attr_helpers();
    return nx_test_finish("test_hostile");
}
