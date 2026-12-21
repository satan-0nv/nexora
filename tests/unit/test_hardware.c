/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "nexora/hardware.h"
#include "nx_test.h"

static void test_cpu(void)
{
    nx_cpu_info cpu;

    nx_test_use_fixture("laptop");
    CHECK_INT(nx_cpu_detect(&cpu), NX_OK);
    CHECK_STR(cpu.model, "12th Gen Intel(R) Core(TM) i7-1260P");
    CHECK_STR(cpu.vendor, "GenuineIntel");
    CHECK_INT(cpu.logical_cpus, 4);
    CHECK_INT(cpu.physical_cores, 2); /* 4 threads on 2 cores */
    CHECK_INT(cpu.packages, 1);
    CHECK_INT(cpu.min_freq_khz, 400000);
    CHECK_INT(cpu.max_freq_khz, 4700000);
    CHECK_STR(cpu.scaling_driver, "intel_pstate");
    CHECK_STR(cpu.governor, "powersave");

    /* Desktop fixture: topology but no cpufreq. */
    nx_test_use_fixture("desktop");
    CHECK_INT(nx_cpu_detect(&cpu), NX_OK);
    CHECK_INT(cpu.logical_cpus, 2);
    CHECK_INT(cpu.physical_cores, 2);
    CHECK_INT(cpu.min_freq_khz, -1);
    CHECK_STR(cpu.scaling_driver, "");

    /* Topology ids of -1 mean "unknown": 8 threads must not collapse to 1 core. */
    nx_test_use_fixture("unknown-topology");
    CHECK_INT(nx_cpu_detect(&cpu), NX_OK);
    CHECK_INT(cpu.logical_cpus, 8);
    CHECK_INT(cpu.physical_cores, 8);
    CHECK_INT(cpu.packages, 1);

    /* No /proc at all. */
    nx_test_use_fixture("bare");
    CHECK_INT(nx_cpu_detect(&cpu), NX_ERR_NOT_FOUND);
    CHECK_INT(nx_cpu_detect(NULL), NX_ERR_INVALID);
}

static void test_other_architectures(void)
{
    nx_cpu_info cpu;
    nx_hardware_report report;

    /* ARM board: no "model name"; the device tree names the board. */
    nx_test_use_fixture("arm-board");
    CHECK_INT(nx_cpu_detect(&cpu), NX_OK);
    CHECK_INT(cpu.logical_cpus, 4);
    CHECK_STR(cpu.model, "Raspberry Pi 4 Model B Rev 1.4");
    CHECK_STR(cpu.vendor, "");
    CHECK_INT(cpu.min_freq_khz, -1);

    /* No PCI bus, SoC GPU on DRM, USB-C as the only power supply. */
    CHECK_INT(nx_hardware_detect(&report), NX_OK);
    CHECK_INT(report.pci.count, 0);
    CHECK_INT(report.gpus.count, 1);
    if (report.gpus.count == 1) {
        CHECK_INT(report.gpus.items[0].is_pci, 0);
        CHECK_STR(report.gpus.items[0].pci.driver, "vc4-drm");
        CHECK_STR(report.gpus.items[0].drm_card, "card0"); /* not card0-HDMI-A-1 */
    }
    CHECK_INT(report.power.battery_count, 0);
    CHECK_INT(report.power.ac_adapters, 1);
    CHECK_INT(report.power.ac_online, 1);
    nx_hardware_report_free(&report);

    /* s390x lists "processor N:" lines instead of "processor : N". */
    nx_test_use_fixture("s390x");
    CHECK_INT(nx_cpu_detect(&cpu), NX_OK);
    CHECK_INT(cpu.logical_cpus, 2);
    CHECK_STR(cpu.vendor, "IBM/S390");

    /* RISC-V: the micro-architecture stands in for the model. */
    nx_test_use_fixture("riscv");
    CHECK_INT(nx_cpu_detect(&cpu), NX_OK);
    CHECK_INT(cpu.logical_cpus, 2);
    CHECK_STR(cpu.model, "sifive,u74-mc");

    /* PowerPC uses the "cpu" key. */
    nx_test_use_fixture("ppc64le");
    CHECK_INT(nx_cpu_detect(&cpu), NX_OK);
    CHECK_INT(cpu.logical_cpus, 2);
    CHECK_STR(cpu.model, "POWER9 (raw), altivec supported");
}

static void test_memory(void)
{
    nx_memory_info mem;

    nx_test_use_fixture("laptop");
    CHECK_INT(nx_memory_detect(&mem), NX_OK);
    CHECK_INT(mem.total_kib, 16314096ULL);
    CHECK_INT(mem.available_kib, 9000000ULL);
    CHECK_INT(mem.swap_total_kib, 4194300ULL);
    CHECK_INT(mem.swap_free_kib, 4000000ULL);

    /* Without MemAvailable the free memory is the best estimate. */
    nx_test_use_fixture("desktop");
    CHECK_INT(nx_memory_detect(&mem), NX_OK);
    CHECK_INT(mem.available_kib, 1000000ULL);
    CHECK_INT(mem.swap_total_kib, 0);

    nx_test_use_fixture("bare");
    CHECK_INT(nx_memory_detect(&mem), NX_ERR_NOT_FOUND);
}

static const nx_pci_device *find_slot(const nx_pci_list *list, const char *slot)
{
    for (size_t i = 0; i < list->count; i++) {
        if (strcmp(list->items[i].slot, slot) == 0)
            return &list->items[i];
    }
    return NULL;
}

static void test_pci_and_gpu(void)
{
    nx_pci_list pci;
    nx_gpu_list gpus;
    const nx_pci_device *audio;

    nx_test_use_fixture("laptop");
    CHECK_INT(nx_pci_scan(&pci), NX_OK);
    CHECK_INT(pci.count, 3);
    audio = find_slot(&pci, "0000:00:1f.3");
    CHECK(audio != NULL);
    if (audio) {
        CHECK_INT(audio->vendor_id, 0x8086);
        CHECK_INT(audio->device_id, 0x51c8);
        CHECK_STR(audio->driver, "snd_hda_intel");
        CHECK_STR(nx_pci_class_name(audio->class_code), "Multimedia controller");
    }

    CHECK_INT(nx_pci_list_resolve_names(&pci), NX_OK);
    audio = find_slot(&pci, "0000:00:1f.3");
    if (audio) {
        CHECK_STR(audio->vendor_name, "Intel Corporation");
        CHECK_STR(audio->device_name, "Alder Lake PCH-P High Definition Audio Controller");
    }
    audio = find_slot(&pci, "0000:01:00.0");
    if (audio)
        CHECK_STR(audio->vendor_name, "NVIDIA Corporation");

    CHECK_INT(nx_gpu_from_pci(&pci, &gpus), NX_OK);
    CHECK_INT(gpus.count, 2); /* the audio device is not a GPU */
    for (size_t i = 0; i < gpus.count; i++) {
        const nx_gpu *g = &gpus.items[i];

        if (strcmp(g->pci.slot, "0000:00:02.0") == 0) {
            CHECK_INT(g->boot_vga, 1);
            CHECK_STR(g->drm_card, "card0");
            CHECK_STR(g->pci.driver, "i915");
        } else {
            CHECK_STR(g->pci.slot, "0000:01:00.0");
            CHECK_INT(g->boot_vga, 0);
            CHECK_STR(g->drm_card, "card1"); /* not "card1-eDP-1" */
            CHECK_STR(g->pci.device_name, "GA106M [GeForce RTX 3060 Mobile / Max-Q]");
        }
    }
    nx_gpu_list_free(&gpus);
    nx_pci_list_free(&pci);

    /* A machine without a PCI bus is fine: empty lists, no error. */
    nx_test_use_fixture("bare");
    CHECK_INT(nx_pci_scan(&pci), NX_OK);
    CHECK_INT(pci.count, 0);
    CHECK_INT(nx_pci_list_resolve_names(&pci), NX_OK);
    CHECK_INT(nx_gpu_from_pci(&pci, &gpus), NX_OK);
    CHECK_INT(gpus.count, 0);
    nx_gpu_list_free(&gpus);
    nx_pci_list_free(&pci);
}

static void test_pci_ids_lookup(void)
{
    char vendor[64], device[96];
    char path[1024];

    snprintf(path, sizeof(path), "%s/laptop/usr/share/hwdata/pci.ids", nx_test_fixtures_root);
    CHECK_INT(nx_pci_ids_lookup(path, 0x8086, 0x46a6, vendor, sizeof(vendor), device,
                                sizeof(device)), NX_OK);
    CHECK_STR(vendor, "Intel Corporation");
    CHECK_STR(device, "Alder Lake-P GT2 [Iris Xe Graphics]");

    /* Unknown device of a known vendor: vendor resolved, device empty. */
    CHECK_INT(nx_pci_ids_lookup(path, 0x8086, 0xffff, vendor, sizeof(vendor), device,
                                sizeof(device)), NX_OK);
    CHECK_STR(vendor, "Intel Corporation");
    CHECK_STR(device, "");

    /* A device id must not match under another vendor. */
    CHECK_INT(nx_pci_ids_lookup(path, 0x10de, 0x46a6, vendor, sizeof(vendor), device,
                                sizeof(device)), NX_OK);
    CHECK_STR(device, "");

    CHECK_INT(nx_pci_ids_lookup("does/not/exist", 1, 1, vendor, sizeof(vendor), device,
                                sizeof(device)), NX_ERR_NOT_FOUND);
    CHECK_INT(nx_pci_ids_lookup(NULL, 1, 1, NULL, 0, NULL, 0), NX_ERR_INVALID);
}

static void test_power_supply(void)
{
    nx_power_supply_info ps;

    nx_test_use_fixture("laptop");
    CHECK_INT(nx_power_supply_scan(&ps), NX_OK);
    CHECK_INT(ps.battery_count, 1); /* the wireless mouse battery is skipped */
    CHECK_INT(ps.ac_adapters, 1);
    CHECK_INT(ps.ac_online, 0);
    if (ps.battery_count == 1) {
        const nx_battery *b = &ps.batteries[0];

        CHECK_STR(b->name, "BAT0");
        CHECK_INT(b->status, NX_BAT_DISCHARGING);
        CHECK_STR(nx_battery_status_name(b->status), "discharging");
        CHECK_INT(b->capacity_pct, 63);
        CHECK_INT(b->energy_full_uwh, 50000000);
        CHECK_INT(nx_battery_health_pct(b), 87); /* 50 / 57 Wh */
        CHECK_INT(b->cycle_count, 212);
        CHECK_INT(b->power_now_uw, 8000000);
        CHECK_STR(b->model, "02DL005");
    }
    nx_power_supply_free(&ps);
    CHECK(ps.batteries == NULL);

    /* Desktop: no power_supply class at all. */
    nx_test_use_fixture("desktop");
    CHECK_INT(nx_power_supply_scan(&ps), NX_OK);
    CHECK_INT(ps.battery_count, 0);
    CHECK_INT(ps.ac_online, -1);
    nx_power_supply_free(&ps);

    CHECK_INT(nx_battery_health_pct(NULL), -1);
}

static void test_report(void)
{
    nx_hardware_report report;

    nx_test_use_fixture("laptop");
    CHECK_INT(nx_hardware_detect(&report), NX_OK);
    CHECK_INT(report.cpu_status, NX_OK);
    CHECK_INT(report.memory_status, NX_OK);
    CHECK_INT(report.gpus.count, 2);
    CHECK_INT(report.power.battery_count, 1);
    nx_hardware_report_free(&report);

    /* One failing detector must not hide the others. */
    nx_test_use_fixture("bare");
    CHECK_INT(nx_hardware_detect(&report), NX_OK);
    CHECK_INT(report.cpu_status, NX_ERR_NOT_FOUND);
    CHECK_INT(report.memory_status, NX_ERR_NOT_FOUND);
    CHECK_INT(report.gpus.count, 0);
    nx_hardware_report_free(&report);
    nx_hardware_report_free(&report); /* double free is harmless */
    CHECK_INT(nx_hardware_detect(NULL), NX_ERR_INVALID);
}

int main(int argc, char **argv)
{
    int rc = nx_test_init(argc, argv);

    if (rc)
        return rc;
    test_cpu();
    test_other_architectures();
    test_memory();
    test_pci_and_gpu();
    test_pci_ids_lookup();
    test_power_supply();
    test_report();
    return nx_test_finish("test_hardware");
}
