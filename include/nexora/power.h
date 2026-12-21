/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef NEXORA_POWER_H
#define NEXORA_POWER_H

/*
 * NEXORA Performance Manager.
 *
 * NEXORA does not write CPU frequencies or firmware knobs itself. Profiles
 * are switched through power-profiles-daemon (D-Bus), which already drives
 * ACPI platform_profile, intel_pstate / amd-pstate EPP and polkit checks.
 * The firmware platform_profile is also read directly so the status is
 * meaningful when the daemon is not running.
 */

#include <stddef.h>

#include "nexora/errors.h"

typedef enum {
    NX_PROFILE_UNKNOWN = 0,
    NX_PROFILE_POWER_SAVER,
    NX_PROFILE_BALANCED,
    NX_PROFILE_PERFORMANCE,
} nx_profile;

#define NX_PROFILE_COUNT 3

/* power-profiles-daemon names: "power-saver", "balanced", "performance". */
const char *nx_profile_name(nx_profile profile);
/* Accepts the daemon names and the aliases "saver", "powersave", "perf". */
nx_profile nx_profile_parse(const char *text);

/* ACPI platform_profile (/sys/firmware/acpi/platform_profile). */
typedef struct {
    char current[32];
    char choices[8][32];
    size_t choice_count;
} nx_platform_profile;

nx_status nx_platform_profile_read(nx_platform_profile *out);
/* "low-power"/"quiet"/"cool" -> power saver, "balanced*" -> balanced, ... */
nx_profile nx_profile_from_platform(const char *platform_choice);

/* State reported by power-profiles-daemon. */
typedef struct {
    nx_profile active;
    nx_profile available[NX_PROFILE_COUNT];
    size_t available_count;
    char degraded[64]; /* PerformanceDegraded reason, "" if none */
} nx_power_state;

/* 1 when this build can talk to power-profiles-daemon (built with sd-bus). */
int nx_power_backend_built(void);

/*
 * NX_ERR_UNSUPPORTED: built without sd-bus.
 * NX_ERR_NOT_FOUND:   power-profiles-daemon is not running.
 * NX_ERR_BUS:         D-Bus failure.
 */
nx_status nx_power_get_state(nx_power_state *out);

/*
 * Asks power-profiles-daemon to switch profile. Same errors as above, plus
 * NX_ERR_UNSUPPORTED when the profile is not offered on this machine and
 * NX_ERR_ACCESS when polkit refuses.
 */
nx_status nx_power_set_profile(nx_profile profile);

/* 1 if profile is in state->available. */
int nx_power_state_offers(const nx_power_state *state, nx_profile profile);

#endif /* NEXORA_POWER_H */
