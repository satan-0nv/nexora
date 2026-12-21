/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "nexora/power.h"

#include <string.h>

#include "nexora/sysfs.h"

const char *nx_profile_name(nx_profile profile)
{
    switch (profile) {
    case NX_PROFILE_POWER_SAVER:
        return "power-saver";
    case NX_PROFILE_BALANCED:
        return "balanced";
    case NX_PROFILE_PERFORMANCE:
        return "performance";
    case NX_PROFILE_UNKNOWN:
        break;
    }
    return "unknown";
}

nx_profile nx_profile_parse(const char *text)
{
    static const struct {
        const char *name;
        nx_profile profile;
    } names[] = {
        {"power-saver", NX_PROFILE_POWER_SAVER},
        {"saver", NX_PROFILE_POWER_SAVER},
        {"powersave", NX_PROFILE_POWER_SAVER},
        {"balanced", NX_PROFILE_BALANCED},
        {"performance", NX_PROFILE_PERFORMANCE},
        {"perf", NX_PROFILE_PERFORMANCE},
    };

    if (!text)
        return NX_PROFILE_UNKNOWN;
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        if (strcmp(text, names[i].name) == 0)
            return names[i].profile;
    }
    return NX_PROFILE_UNKNOWN;
}

nx_profile nx_profile_from_platform(const char *choice)
{
    if (!choice)
        return NX_PROFILE_UNKNOWN;
    /* Choices defined in Documentation/ABI/testing/sysfs-platform_profile. */
    if (strcmp(choice, "low-power") == 0 || strcmp(choice, "quiet") == 0 ||
        strcmp(choice, "cool") == 0)
        return NX_PROFILE_POWER_SAVER;
    if (nx_starts_with(choice, "balanced"))
        return NX_PROFILE_BALANCED;
    if (strcmp(choice, "performance") == 0 || strcmp(choice, "max-power") == 0)
        return NX_PROFILE_PERFORMANCE;
    return NX_PROFILE_UNKNOWN;
}

nx_status nx_platform_profile_read(nx_platform_profile *out)
{
    char choices[256];
    char *cursor;
    nx_status st;

    if (!out)
        return NX_ERR_INVALID;
    memset(out, 0, sizeof(*out));

    st = nx_read_attr(out->current, sizeof(out->current), "/sys/firmware/acpi/platform_profile");
    if (st != NX_OK)
        return st;
    if (nx_read_attr(choices, sizeof(choices), "/sys/firmware/acpi/platform_profile_choices") !=
        NX_OK)
        return NX_OK; /* current value alone is still useful */

    cursor = choices;
    while (*cursor && out->choice_count < sizeof(out->choices) / sizeof(out->choices[0])) {
        size_t len;

        while (*cursor == ' ')
            cursor++;
        len = strcspn(cursor, " ");
        if (len == 0)
            break;
        if (len < sizeof(out->choices[0])) {
            memcpy(out->choices[out->choice_count], cursor, len);
            out->choices[out->choice_count][len] = '\0';
            out->choice_count++;
        }
        cursor += len;
    }
    return NX_OK;
}

int nx_power_state_offers(const nx_power_state *state, nx_profile profile)
{
    if (!state)
        return 0;
    for (size_t i = 0; i < state->available_count; i++) {
        if (state->available[i] == profile)
            return 1;
    }
    return 0;
}
