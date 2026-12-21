/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "nexora/hardware.h"

#include <string.h>

#include "nexora/logger.h"

nx_status nx_hardware_detect(nx_hardware_report *report)
{
    if (!report)
        return NX_ERR_INVALID;
    memset(report, 0, sizeof(*report));

    report->cpu_status = nx_cpu_detect(&report->cpu);
    if (report->cpu_status == NX_ERR_NOMEM)
        goto nomem;
    if (report->cpu_status != NX_OK)
        nx_info("CPU detection: %s", nx_strerror(report->cpu_status));

    report->memory_status = nx_memory_detect(&report->memory);
    if (report->memory_status != NX_OK)
        nx_info("memory detection: %s", nx_strerror(report->memory_status));

    report->pci_status = nx_pci_scan(&report->pci);
    if (report->pci_status == NX_ERR_NOMEM)
        goto nomem;
    if (report->pci_status == NX_OK) {
        /* Missing pci.ids only means numeric IDs are shown. */
        nx_pci_list_resolve_names(&report->pci);
        if (nx_gpu_from_pci(&report->pci, &report->gpus) == NX_ERR_NOMEM)
            goto nomem;
    } else {
        nx_info("PCI scan: %s", nx_strerror(report->pci_status));
    }
    /* SoC GPUs (ARM, RISC-V) are not on a PCI bus. */
    if (nx_gpu_add_platform(&report->gpus) == NX_ERR_NOMEM)
        goto nomem;

    report->power_status = nx_power_supply_scan(&report->power);
    if (report->power_status == NX_ERR_NOMEM)
        goto nomem;
    if (report->power_status != NX_OK)
        nx_info("power supply scan: %s", nx_strerror(report->power_status));
    return NX_OK;

nomem:
    nx_hardware_report_free(report);
    return NX_ERR_NOMEM;
}

void nx_hardware_report_free(nx_hardware_report *report)
{
    if (!report)
        return;
    nx_gpu_list_free(&report->gpus);
    nx_pci_list_free(&report->pci);
    nx_power_supply_free(&report->power);
}
