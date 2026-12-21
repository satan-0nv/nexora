/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "nexora/hardware.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nexora/config.h"
#include "nexora/sysfs.h"

static const char *const class_names[] = {
    [0x00] = "Unclassified device",
    [0x01] = "Mass storage controller",
    [0x02] = "Network controller",
    [0x03] = "Display controller",
    [0x04] = "Multimedia controller",
    [0x05] = "Memory controller",
    [0x06] = "Bridge",
    [0x07] = "Communication controller",
    [0x08] = "Generic system peripheral",
    [0x09] = "Input device controller",
    [0x0a] = "Docking station",
    [0x0b] = "Processor",
    [0x0c] = "Serial bus controller",
    [0x0d] = "Wireless controller",
    [0x0e] = "Intelligent controller",
    [0x0f] = "Satellite communications controller",
    [0x10] = "Encryption controller",
    [0x11] = "Signal processing controller",
    [0x12] = "Processing accelerator",
    [0x13] = "Non-Essential Instrumentation",
};

const char *nx_pci_class_name(unsigned class_code)
{
    unsigned base = (class_code >> 16) & 0xffu;

    if (base < sizeof(class_names) / sizeof(class_names[0]) && class_names[base])
        return class_names[base];
    if (base == 0x40)
        return "Coprocessor";
    return "Unassigned class";
}

/* Finds "KEY=value" in a uevent file body and copies value. */
static void uevent_value(const char *uevent, const char *key, char *buf, size_t size)
{
    size_t key_len = strlen(key);
    const char *line = uevent;

    buf[0] = '\0';
    while (line && *line) {
        const char *eol = strchr(line, '\n');
        size_t len = eol ? (size_t)(eol - line) : strlen(line);

        if (len > key_len && strncmp(line, key, key_len) == 0 && line[key_len] == '=') {
            size_t value_len = len - key_len - 1;

            if (value_len >= size)
                value_len = size - 1;
            memcpy(buf, line + key_len + 1, value_len);
            buf[value_len] = '\0';
            return;
        }
        line = eol ? eol + 1 : NULL;
    }
}

static nx_status read_device(const char *slot, nx_pci_device *dev)
{
    unsigned long vendor, device, class_code;
    char uevent[1024];
    nx_status st;

    memset(dev, 0, sizeof(*dev));
    nx_strlcpy(dev->slot, slot, sizeof(dev->slot));

    st = nx_read_attr_hex(&vendor, "/sys/bus/pci/devices/%s/vendor", slot);
    if (st != NX_OK)
        return st;
    st = nx_read_attr_hex(&device, "/sys/bus/pci/devices/%s/device", slot);
    if (st != NX_OK)
        return st;
    st = nx_read_attr_hex(&class_code, "/sys/bus/pci/devices/%s/class", slot);
    if (st != NX_OK)
        return st;
    dev->vendor_id = (unsigned)(vendor & 0xffffu);
    dev->device_id = (unsigned)(device & 0xffffu);
    dev->class_code = (unsigned)(class_code & 0xffffffu);

    if (nx_read_attr(uevent, sizeof(uevent), "/sys/bus/pci/devices/%s/uevent", slot) == NX_OK)
        uevent_value(uevent, "DRIVER", dev->driver, sizeof(dev->driver));
    return NX_OK;
}

nx_status nx_pci_scan(nx_pci_list *out)
{
    nx_dirlist dirs;
    nx_status st;

    if (!out)
        return NX_ERR_INVALID;
    out->items = NULL;
    out->count = 0;

    st = nx_list_dir(&dirs, "/sys/bus/pci/devices");
    if (st == NX_ERR_NOT_FOUND)
        return NX_OK; /* no PCI bus (some ARM boards, containers) */
    if (st != NX_OK)
        return st;

    if (dirs.count > 0) {
        out->items = calloc(dirs.count, sizeof(*out->items));
        if (!out->items) {
            nx_dirlist_free(&dirs);
            return NX_ERR_NOMEM;
        }
    }
    for (size_t i = 0; i < dirs.count; i++) {
        nx_status dev_st = read_device(dirs.names[i], &out->items[out->count]);

        if (dev_st == NX_OK)
            out->count++;
        else
            nx_debug("skipping PCI device %s: %s", dirs.names[i], nx_strerror(dev_st));
    }
    nx_dirlist_free(&dirs);
    return NX_OK;
}

void nx_pci_list_free(nx_pci_list *list)
{
    if (!list)
        return;
    free(list->items);
    list->items = NULL;
    list->count = 0;
}

/* Parses exactly four hex digits followed by whitespace. */
static int parse_id(const char *s, unsigned *out)
{
    unsigned value = 0;

    for (int i = 0; i < 4; i++) {
        int c = (unsigned char)s[i];

        if (!isxdigit(c))
            return -1;
        value = value * 16u + (unsigned)(isdigit(c) ? c - '0' : tolower(c) - 'a' + 10);
    }
    if (s[4] != ' ' && s[4] != '\t')
        return -1;
    *out = value;
    return 0;
}

/*
 * Resolves the names of every device in one pass over pci.ids, which is
 * about 1.5 MB: scanning it once per device would be needlessly slow.
 */
static nx_status resolve_from_file(const char *ids_path, nx_pci_device *devs, size_t count)
{
    char line[512];
    unsigned vendor = 0;
    int vendor_used = 0;
    FILE *f = fopen(ids_path, "r");

    if (!f)
        return nx_status_from_errno(errno);

    while (fgets(line, sizeof(line), f)) {
        size_t len = strlen(line);
        unsigned id;
        char *name;

        /* Drop the rest of an over-long line so it is not parsed as a new entry. */
        if (len > 0 && line[len - 1] != '\n' && !feof(f)) {
            int c;

            while ((c = fgetc(f)) != EOF && c != '\n')
                ;
        }
        if (line[0] == '#' || line[0] == '\n')
            continue;
        if (line[0] == 'C' && line[1] == ' ')
            break; /* device classes follow the vendor list */

        if (line[0] != '\t') {
            if (parse_id(line, &id) != 0)
                continue;
            vendor = id;
            vendor_used = 0;
            name = nx_trim(line + 4);
            for (size_t i = 0; i < count; i++) {
                if (devs[i].vendor_id == vendor) {
                    nx_strlcpy(devs[i].vendor_name, name, sizeof(devs[i].vendor_name));
                    vendor_used = 1;
                }
            }
        } else if (vendor_used && line[1] != '\t') {
            if (parse_id(line + 1, &id) != 0)
                continue;
            name = nx_trim(line + 5);
            for (size_t i = 0; i < count; i++) {
                if (devs[i].vendor_id == vendor && devs[i].device_id == id)
                    nx_strlcpy(devs[i].device_name, name, sizeof(devs[i].device_name));
            }
        }
    }
    if (ferror(f)) {
        fclose(f);
        return NX_ERR_IO;
    }
    fclose(f);
    return NX_OK;
}

nx_status nx_pci_ids_lookup(const char *ids_path, unsigned vendor_id, unsigned device_id,
                            char *vendor_name, size_t vendor_size,
                            char *device_name, size_t device_size)
{
    nx_pci_device dev;
    nx_status st;

    if (!ids_path)
        return NX_ERR_INVALID;
    memset(&dev, 0, sizeof(dev));
    dev.vendor_id = vendor_id;
    dev.device_id = device_id;
    st = resolve_from_file(ids_path, &dev, 1);
    if (vendor_name && vendor_size)
        nx_strlcpy(vendor_name, dev.vendor_name, vendor_size);
    if (device_name && device_size)
        nx_strlcpy(device_name, dev.device_name, device_size);
    return st;
}

nx_status nx_pci_list_resolve_names(nx_pci_list *list)
{
    char path[1024];
    nx_status st;

    if (!list)
        return NX_ERR_INVALID;
    if (list->count == 0)
        return NX_OK;
    st = nx_path(path, sizeof(path), "%s", NX_PCI_IDS_PATH);
    if (st != NX_OK)
        return st;
    st = resolve_from_file(path, list->items, list->count);
    if (st != NX_OK)
        nx_debug("cannot read %s: %s", path, nx_strerror(st));
    return st;
}
