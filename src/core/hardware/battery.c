/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "nexora/hardware.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include "nexora/sysfs.h"

#define PS "/sys/class/power_supply"

/*
 * Real batteries stay many orders of magnitude below this (1e12 uWh = 1 MWh).
 * Larger values are treated as invalid, which keeps every product and cast
 * below in range even when the attribute files are hostile.
 */
#define NX_ATTR_LIMIT 1000000000000LL

const char *nx_battery_status_name(nx_battery_status status)
{
    switch (status) {
    case NX_BAT_CHARGING:
        return "charging";
    case NX_BAT_DISCHARGING:
        return "discharging";
    case NX_BAT_NOT_CHARGING:
        return "not charging";
    case NX_BAT_FULL:
        return "full";
    case NX_BAT_UNKNOWN:
        break;
    }
    return "unknown";
}

static nx_battery_status parse_status(const char *text)
{
    if (strcmp(text, "Charging") == 0)
        return NX_BAT_CHARGING;
    if (strcmp(text, "Discharging") == 0)
        return NX_BAT_DISCHARGING;
    if (strcmp(text, "Not charging") == 0)
        return NX_BAT_NOT_CHARGING;
    if (strcmp(text, "Full") == 0)
        return NX_BAT_FULL;
    return NX_BAT_UNKNOWN;
}

static long long read_ll_or(const char *supply, const char *attr, long long fallback)
{
    long long value;

    if (nx_read_attr_ll(&value, PS "/%s/%s", supply, attr) == NX_OK && value >= 0 &&
        value <= NX_ATTR_LIMIT)
        return value;
    return fallback;
}

/*
 * Batteries report either energy (µWh) or charge (µAh). Charge is converted
 * with the design voltage so callers always get energy.
 */
static long long read_energy(const char *supply, const char *energy_attr,
                             const char *charge_attr, long long voltage_uv)
{
    long long value = read_ll_or(supply, energy_attr, -1);

    if (value >= 0)
        return value;
    value = read_ll_or(supply, charge_attr, -1);
    if (value < 0 || voltage_uv <= 0)
        return -1;
    /* µAh * µV / 1e6 = µWh, computed in two steps to avoid overflow. */
    return (value / 1000) * (voltage_uv / 1000);
}

static void read_battery(const char *supply, nx_battery *bat)
{
    char text[64];
    long long voltage;

    memset(bat, 0, sizeof(*bat));
    nx_strlcpy(bat->name, supply, sizeof(bat->name));
    nx_read_attr(bat->manufacturer, sizeof(bat->manufacturer), PS "/%s/manufacturer", supply);
    nx_read_attr(bat->model, sizeof(bat->model), PS "/%s/model_name", supply);
    nx_read_attr(bat->technology, sizeof(bat->technology), PS "/%s/technology", supply);

    bat->status = NX_BAT_UNKNOWN;
    if (nx_read_attr(text, sizeof(text), PS "/%s/status", supply) == NX_OK)
        bat->status = parse_status(text);

    {
        long long capacity = read_ll_or(supply, "capacity", -1);
        long long cycles = read_ll_or(supply, "cycle_count", -1);

        bat->capacity_pct = capacity > 100 ? 100 : (int)capacity;
        bat->cycle_count = cycles > INT_MAX ? -1 : (int)cycles;
    }

    voltage = read_ll_or(supply, "voltage_min_design", -1);
    if (voltage < 0)
        voltage = read_ll_or(supply, "voltage_now", -1);
    bat->energy_now_uwh = read_energy(supply, "energy_now", "charge_now", voltage);
    bat->energy_full_uwh = read_energy(supply, "energy_full", "charge_full", voltage);
    bat->energy_design_uwh = read_energy(supply, "energy_full_design", "charge_full_design", voltage);

    bat->power_now_uw = read_ll_or(supply, "power_now", -1);
    if (bat->power_now_uw < 0) {
        long long current = read_ll_or(supply, "current_now", -1);
        long long volt_now = read_ll_or(supply, "voltage_now", -1);

        if (current >= 0 && volt_now > 0)
            bat->power_now_uw = (current / 1000) * (volt_now / 1000);
    }

    /* Some firmware only reports energy, not the percentage. */
    if (bat->capacity_pct < 0 && bat->energy_now_uwh >= 0 && bat->energy_full_uwh > 0) {
        long long pct = bat->energy_now_uwh * 100 / bat->energy_full_uwh;

        bat->capacity_pct = pct > 100 ? 100 : (int)pct;
    }
}

int nx_battery_health_pct(const nx_battery *bat)
{
    if (!bat || bat->energy_full_uwh < 0 || bat->energy_design_uwh <= 0)
        return -1;
    {
        long long pct = bat->energy_full_uwh * 100 / bat->energy_design_uwh;

        return pct > 999 ? 999 : (int)pct;
    }
}

nx_status nx_power_supply_scan(nx_power_supply_info *out)
{
    nx_dirlist supplies;
    nx_status st;
    unsigned usb_supplies = 0;
    int usb_online = 0;

    if (!out)
        return NX_ERR_INVALID;
    memset(out, 0, sizeof(*out));
    out->ac_online = -1;

    st = nx_list_dir(&supplies, PS);
    if (st == NX_ERR_NOT_FOUND)
        return NX_OK; /* desktop without any power supply class */
    if (st != NX_OK)
        return st;

    if (supplies.count > 0) {
        out->batteries = calloc(supplies.count, sizeof(*out->batteries));
        if (!out->batteries) {
            nx_dirlist_free(&supplies);
            return NX_ERR_NOMEM;
        }
    }

    for (size_t i = 0; i < supplies.count; i++) {
        const char *name = supplies.names[i];
        char type[32], scope[32];
        long long online;

        if (nx_read_attr(type, sizeof(type), PS "/%s/type", name) != NX_OK)
            continue;
        if (strcmp(type, "Mains") == 0) {
            out->ac_adapters++;
            if (nx_read_attr_ll(&online, PS "/%s/online", name) == NX_OK && online > 0)
                out->ac_online = 1;
            else if (out->ac_online < 0)
                out->ac_online = 0;
        } else if (nx_starts_with(type, "USB")) {
            /* USB / USB_C / USB_PD ...: laptops charged only over USB-C. */
            usb_supplies++;
            if (nx_read_attr_ll(&online, PS "/%s/online", name) == NX_OK && online > 0)
                usb_online = 1;
        } else if (strcmp(type, "Battery") == 0) {
            /* Mice, keyboards and headsets expose scope "Device". */
            if (nx_read_attr(scope, sizeof(scope), PS "/%s/scope", name) == NX_OK &&
                strcmp(scope, "Device") == 0)
                continue;
            read_battery(name, &out->batteries[out->battery_count++]);
        }
    }
    nx_dirlist_free(&supplies);

    /* Heuristic: only when no Mains adapter exists, USB supplies tell AC state. */
    if (out->ac_adapters == 0 && usb_supplies > 0) {
        out->ac_adapters = usb_supplies;
        out->ac_online = usb_online;
    }

    if (out->battery_count == 0) {
        free(out->batteries);
        out->batteries = NULL;
    }
    return NX_OK;
}

void nx_power_supply_free(nx_power_supply_info *info)
{
    if (!info)
        return;
    free(info->batteries);
    info->batteries = NULL;
    info->battery_count = 0;
}
