/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "nexora/power.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "nexora/logger.h"
#include "nexora/sysfs.h"

#ifdef NX_HAVE_SDBUS

#include <systemd/sd-bus.h>

#define PPD_SERVICE "net.hadess.PowerProfiles"
#define PPD_PATH "/net/hadess/PowerProfiles"
#define PPD_IFACE "net.hadess.PowerProfiles"
#define BUS_TIMEOUT_US (5ULL * 1000 * 1000)

int nx_power_backend_built(void)
{
    return 1;
}

static nx_status map_bus_error(const sd_bus_error *err, int r)
{
    if (err && err->name) {
        if (strcmp(err->name, SD_BUS_ERROR_SERVICE_UNKNOWN) == 0 ||
            strcmp(err->name, SD_BUS_ERROR_NAME_HAS_NO_OWNER) == 0)
            return NX_ERR_NOT_FOUND;
        if (strcmp(err->name, SD_BUS_ERROR_ACCESS_DENIED) == 0 ||
            strcmp(err->name, SD_BUS_ERROR_AUTH_FAILED) == 0 ||
            strcmp(err->name, "org.freedesktop.PolicyKit1.Error.NotAuthorized") == 0)
            return NX_ERR_ACCESS;
        if (strcmp(err->name, SD_BUS_ERROR_INVALID_ARGS) == 0)
            return NX_ERR_UNSUPPORTED;
        nx_debug("D-Bus error %s: %s", err->name, err->message ? err->message : "");
    }
    return r == -ENOMEM ? NX_ERR_NOMEM : NX_ERR_BUS;
}

static nx_status open_bus(sd_bus **bus)
{
    int r = sd_bus_open_system(bus);

    if (r < 0) {
        nx_debug("cannot open the system bus: %d", r);
        return r == -ENOMEM ? NX_ERR_NOMEM : NX_ERR_BUS;
    }
    return NX_OK;
}

static nx_status read_string_property(sd_bus *bus, const char *property, char **out)
{
    sd_bus_error err = SD_BUS_ERROR_NULL;
    int r = sd_bus_get_property_string(bus, PPD_SERVICE, PPD_PATH, PPD_IFACE, property, &err, out);
    nx_status st = r < 0 ? map_bus_error(&err, r) : NX_OK;

    sd_bus_error_free(&err);
    return st;
}

/* Profiles: a{sv} entries with a "Profile" string. */
static nx_status read_available(sd_bus *bus, nx_power_state *state)
{
    sd_bus_error err = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = NULL;
    char *profile = NULL;
    nx_status st = NX_OK;
    int r;

    r = sd_bus_get_property(bus, PPD_SERVICE, PPD_PATH, PPD_IFACE, "Profiles", &err, &reply, "aa{sv}");
    if (r < 0) {
        st = map_bus_error(&err, r);
        goto out;
    }
    r = sd_bus_message_enter_container(reply, 'a', "a{sv}");
    if (r < 0)
        goto parse_error;
    while ((r = sd_bus_message_enter_container(reply, 'a', "{sv}")) > 0) {
        while ((r = sd_bus_message_enter_container(reply, 'e', "sv")) > 0) {
            const char *key;
            const char *value = NULL;

            r = sd_bus_message_read(reply, "s", &key);
            if (r < 0)
                goto parse_error;
            if (strcmp(key, "Profile") == 0) {
                r = sd_bus_message_read(reply, "v", "s", &value);
                if (r < 0)
                    goto parse_error;
                profile = strdup(value);
                if (!profile) {
                    st = NX_ERR_NOMEM;
                    goto out;
                }
            } else {
                r = sd_bus_message_skip(reply, "v");
                if (r < 0)
                    goto parse_error;
            }
            sd_bus_message_exit_container(reply);
        }
        if (r < 0)
            goto parse_error;
        sd_bus_message_exit_container(reply);
        if (profile) {
            nx_profile p = nx_profile_parse(profile);

            if (p != NX_PROFILE_UNKNOWN && state->available_count < NX_PROFILE_COUNT)
                state->available[state->available_count++] = p;
            free(profile);
            profile = NULL;
        }
    }
    if (r < 0)
        goto parse_error;
    goto out;

parse_error:
    st = NX_ERR_PARSE;
out:
    free(profile);
    sd_bus_message_unref(reply);
    sd_bus_error_free(&err);
    return st;
}

nx_status nx_power_get_state(nx_power_state *out)
{
    sd_bus *bus = NULL;
    char *active = NULL;
    char *degraded = NULL;
    nx_status st;

    if (!out)
        return NX_ERR_INVALID;
    memset(out, 0, sizeof(*out));

    st = open_bus(&bus);
    if (st != NX_OK)
        return st;

    st = read_string_property(bus, "ActiveProfile", &active);
    if (st != NX_OK)
        goto out;
    out->active = nx_profile_parse(active);

    st = read_available(bus, out);
    if (st != NX_OK)
        goto out;

    /* Absent on older daemons: not an error. */
    if (read_string_property(bus, "PerformanceDegraded", &degraded) == NX_OK && degraded)
        nx_strlcpy(out->degraded, degraded, sizeof(out->degraded));
out:
    free(active);
    free(degraded);
    sd_bus_flush_close_unref(bus);
    return st;
}

nx_status nx_power_set_profile(nx_profile profile)
{
    sd_bus *bus = NULL;
    sd_bus_error err = SD_BUS_ERROR_NULL;
    nx_power_state state;
    nx_status st;
    int r;

    if (profile == NX_PROFILE_UNKNOWN)
        return NX_ERR_INVALID;

    /* Refuse early, with a clear reason, instead of surfacing a D-Bus error. */
    st = nx_power_get_state(&state);
    if (st != NX_OK)
        return st;
    if (!nx_power_state_offers(&state, profile))
        return NX_ERR_UNSUPPORTED;

    st = open_bus(&bus);
    if (st != NX_OK)
        return st;
    r = sd_bus_set_property(bus, PPD_SERVICE, PPD_PATH, PPD_IFACE, "ActiveProfile", &err, "s",
                            nx_profile_name(profile));
    st = r < 0 ? map_bus_error(&err, r) : NX_OK;
    sd_bus_error_free(&err);
    sd_bus_flush_close_unref(bus);
    return st;
}

#else /* !NX_HAVE_SDBUS */

int nx_power_backend_built(void)
{
    return 0;
}

nx_status nx_power_get_state(nx_power_state *out)
{
    if (out)
        memset(out, 0, sizeof(*out));
    return NX_ERR_UNSUPPORTED;
}

nx_status nx_power_set_profile(nx_profile profile)
{
    (void)profile;
    return NX_ERR_UNSUPPORTED;
}

#endif
