/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include <string.h>

#include "cli.h"
#include "nexora/hardware.h"
#include "nexora/logger.h"
#include "nexora/power.h"

static int report_failure(const char *what, nx_status st)
{
    switch (st) {
    case NX_ERR_UNSUPPORTED:
        fprintf(stderr, "nexora: %s: %s\n", what,
                nx_power_backend_built() ? "this profile is not offered on this machine"
                                         : "this build has no power-profiles-daemon support");
        break;
    case NX_ERR_NOT_FOUND:
        fprintf(stderr, "nexora: %s: power-profiles-daemon is not running "
                        "(systemctl enable --now power-profiles-daemon)\n", what);
        break;
    case NX_ERR_ACCESS:
        fprintf(stderr, "nexora: %s: not authorised (polkit refused the request)\n", what);
        break;
    default:
        fprintf(stderr, "nexora: %s: %s\n", what, nx_strerror(st));
    }
    return 1;
}

static int show_status(void)
{
    nx_power_state state;
    nx_platform_profile platform;
    nx_status st = nx_power_get_state(&state);
    nx_status plat_st = nx_platform_profile_read(&platform);

    if (st != NX_OK) {
        /* The firmware profile is still worth showing without the daemon. */
        if (plat_st == NX_OK)
            printf("Firmware platform profile: %s\n", platform.current);
        return report_failure("status", st);
    }
    printf("Active profile: %s\n", nx_profile_name(state.active));
    fputs("Available:      ", stdout);
    for (size_t i = 0; i < state.available_count; i++)
        printf("%s%s", i ? ", " : "", nx_profile_name(state.available[i]));
    putchar('\n');
    if (state.degraded[0])
        printf("Performance is degraded: %s\n", state.degraded);
    if (plat_st == NX_OK)
        printf("Firmware platform profile: %s\n", platform.current);
    return 0;
}

static int set_and_confirm(nx_profile profile)
{
    nx_power_state state;
    nx_status st = nx_power_set_profile(profile);

    if (st != NX_OK)
        return report_failure(nx_profile_name(profile), st);
    /* Read back: the daemon may have refused silently or been overridden. */
    st = nx_power_get_state(&state);
    if (st != NX_OK)
        return report_failure("verify", st);
    if (state.active != profile) {
        fprintf(stderr, "nexora: requested %s but the daemon reports %s\n",
                nx_profile_name(profile), nx_profile_name(state.active));
        return 1;
    }
    nx_info("profile set to %s", nx_profile_name(profile));
    printf("Active profile: %s\n", nx_profile_name(state.active));
    return 0;
}

/* Balanced on mains or when there is no battery, power saver on battery. */
static int auto_profile(void)
{
    nx_power_supply_info power;
    nx_profile wanted = NX_PROFILE_BALANCED;
    nx_power_state state;
    nx_status st = nx_power_supply_scan(&power);
    int rc;

    if (st != NX_OK)
        return report_failure("auto", st);
    if (power.battery_count > 0 && power.ac_online == 0)
        wanted = NX_PROFILE_POWER_SAVER;
    nx_power_supply_free(&power);

    /* Power saver is not offered everywhere: fall back to balanced. */
    if (wanted == NX_PROFILE_POWER_SAVER && nx_power_get_state(&state) == NX_OK &&
        !nx_power_state_offers(&state, wanted)) {
        nx_info("power-saver not offered, keeping balanced");
        wanted = NX_PROFILE_BALANCED;
    }
    rc = set_and_confirm(wanted);
    return rc;
}

int cmd_performance(int argc, char **argv)
{
    const char *action = argc > 1 ? argv[1] : "status";
    nx_profile profile;

    if (argc > 2) {
        fputs("usage: nexora performance [status|auto|balanced|performance|power-saver]\n", stderr);
        return 2;
    }
    if (strcmp(action, "status") == 0)
        return show_status();
    if (strcmp(action, "auto") == 0)
        return auto_profile();
    profile = nx_profile_parse(action);
    if (profile == NX_PROFILE_UNKNOWN) {
        fprintf(stderr, "nexora performance: unknown profile '%s'\n", action);
        return 2;
    }
    return set_and_confirm(profile);
}
