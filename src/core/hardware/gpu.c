/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "nexora/hardware.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#include "nexora/sysfs.h"

#define PCI_BASE_CLASS_DISPLAY 0x03u

/* "card0" yes, "card0-eDP-1" (a connector) and "renderD128" no. */
static int is_card_node(const char *name)
{
    if (!nx_starts_with(name, "card") || !name[4])
        return 0;
    for (const char *p = name + 4; *p; p++) {
        if (!isdigit((unsigned char)*p))
            return 0;
    }
    return 1;
}

static void find_drm_card(nx_gpu *gpu, const nx_dirlist *cards)
{
    for (size_t i = 0; i < cards->count; i++) {
        char uevent[1024];
        const char *slot;

        if (!is_card_node(cards->names[i]))
            continue;
        if (nx_read_attr_multi(uevent, sizeof(uevent), "/sys/class/drm/%s/device/uevent",
                         cards->names[i]) != NX_OK)
            continue;
        slot = strstr(uevent, "PCI_SLOT_NAME=");
        if (!slot)
            continue;
        slot += strlen("PCI_SLOT_NAME=");
        if (strncmp(slot, gpu->pci.slot, strlen(gpu->pci.slot)) == 0 &&
            (slot[strlen(gpu->pci.slot)] == '\n' || slot[strlen(gpu->pci.slot)] == '\0')) {
            nx_strlcpy(gpu->drm_card, cards->names[i], sizeof(gpu->drm_card));
            return;
        }
    }
}

nx_status nx_gpu_from_pci(const nx_pci_list *pci, nx_gpu_list *out)
{
    nx_dirlist cards = {0};
    size_t wanted = 0;

    if (!pci || !out)
        return NX_ERR_INVALID;
    out->items = NULL;
    out->count = 0;

    for (size_t i = 0; i < pci->count; i++) {
        if (((pci->items[i].class_code >> 16) & 0xffu) == PCI_BASE_CLASS_DISPLAY)
            wanted++;
    }
    if (wanted == 0)
        return NX_OK;

    out->items = calloc(wanted, sizeof(*out->items));
    if (!out->items)
        return NX_ERR_NOMEM;

    /* Missing /sys/class/drm (no DRM driver loaded) only loses card names. */
    if (nx_list_dir(&cards, "/sys/class/drm") == NX_ERR_NOMEM) {
        nx_gpu_list_free(out);
        return NX_ERR_NOMEM;
    }

    for (size_t i = 0; i < pci->count; i++) {
        nx_gpu *gpu;
        long long boot_vga;

        if (((pci->items[i].class_code >> 16) & 0xffu) != PCI_BASE_CLASS_DISPLAY)
            continue;
        gpu = &out->items[out->count++];
        gpu->pci = pci->items[i];
        gpu->is_pci = 1;
        gpu->boot_vga = -1;
        if (nx_read_attr_ll(&boot_vga, "/sys/bus/pci/devices/%s/boot_vga", gpu->pci.slot) == NX_OK)
            gpu->boot_vga = boot_vga ? 1 : 0;
        find_drm_card(gpu, &cards);
    }
    nx_dirlist_free(&cards);
    return NX_OK;
}

nx_status nx_gpu_add_platform(nx_gpu_list *out)
{
    nx_dirlist cards;
    nx_status st;

    if (!out)
        return NX_ERR_INVALID;
    st = nx_list_dir(&cards, "/sys/class/drm");
    if (st == NX_ERR_NOT_FOUND)
        return NX_OK;
    if (st != NX_OK)
        return st;

    for (size_t i = 0; i < cards.count; i++) {
        char uevent[1024];
        nx_gpu *grown, *gpu;

        if (!is_card_node(cards.names[i]))
            continue;
        if (nx_read_attr_multi(uevent, sizeof(uevent), "/sys/class/drm/%s/device/uevent",
                               cards.names[i]) != NX_OK)
            continue;
        if (strstr(uevent, "PCI_SLOT_NAME=") != NULL)
            continue; /* a PCI GPU: already listed by nx_gpu_from_pci */

        grown = realloc(out->items, (out->count + 1) * sizeof(*grown));
        if (!grown) {
            st = NX_ERR_NOMEM;
            break;
        }
        out->items = grown;
        gpu = &out->items[out->count++];
        memset(gpu, 0, sizeof(*gpu));
        gpu->is_pci = 0;
        gpu->boot_vga = -1;
        nx_strlcpy(gpu->pci.slot, "platform", sizeof(gpu->pci.slot));
        nx_uevent_value(uevent, "DRIVER", gpu->pci.driver, sizeof(gpu->pci.driver));
        nx_strlcpy(gpu->drm_card, cards.names[i], sizeof(gpu->drm_card));
    }
    nx_dirlist_free(&cards);
    return st;
}

void nx_gpu_list_free(nx_gpu_list *list)
{
    if (!list)
        return;
    free(list->items);
    list->items = NULL;
    list->count = 0;
}
