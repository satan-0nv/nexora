/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "nexora/power.h"
#include "nx_test.h"

static void test_profile_names(void)
{
    CHECK_STR(nx_profile_name(NX_PROFILE_POWER_SAVER), "power-saver");
    CHECK_STR(nx_profile_name(NX_PROFILE_BALANCED), "balanced");
    CHECK_STR(nx_profile_name(NX_PROFILE_PERFORMANCE), "performance");
    CHECK_STR(nx_profile_name(NX_PROFILE_UNKNOWN), "unknown");

    for (int p = NX_PROFILE_POWER_SAVER; p <= NX_PROFILE_PERFORMANCE; p++)
        CHECK_INT(nx_profile_parse(nx_profile_name((nx_profile)p)), p); /* round trip */

    CHECK_INT(nx_profile_parse("saver"), NX_PROFILE_POWER_SAVER);
    CHECK_INT(nx_profile_parse("perf"), NX_PROFILE_PERFORMANCE);
    CHECK_INT(nx_profile_parse("Balanced"), NX_PROFILE_UNKNOWN); /* case-sensitive */
    CHECK_INT(nx_profile_parse(""), NX_PROFILE_UNKNOWN);
    CHECK_INT(nx_profile_parse(NULL), NX_PROFILE_UNKNOWN);
}

static void test_platform_mapping(void)
{
    CHECK_INT(nx_profile_from_platform("low-power"), NX_PROFILE_POWER_SAVER);
    CHECK_INT(nx_profile_from_platform("quiet"), NX_PROFILE_POWER_SAVER);
    CHECK_INT(nx_profile_from_platform("cool"), NX_PROFILE_POWER_SAVER);
    CHECK_INT(nx_profile_from_platform("balanced"), NX_PROFILE_BALANCED);
    CHECK_INT(nx_profile_from_platform("balanced-performance"), NX_PROFILE_BALANCED);
    CHECK_INT(nx_profile_from_platform("performance"), NX_PROFILE_PERFORMANCE);
    CHECK_INT(nx_profile_from_platform("custom"), NX_PROFILE_UNKNOWN);
    CHECK_INT(nx_profile_from_platform(NULL), NX_PROFILE_UNKNOWN);
}

static void test_platform_profile_read(void)
{
    nx_platform_profile pp;

    nx_test_use_fixture("laptop");
    CHECK_INT(nx_platform_profile_read(&pp), NX_OK);
    CHECK_STR(pp.current, "balanced");
    CHECK_INT(pp.choice_count, 3);
    if (pp.choice_count == 3) {
        CHECK_STR(pp.choices[0], "performance");
        CHECK_STR(pp.choices[2], "low-power");
    }

    /* Hardware without ACPI platform_profile. */
    nx_test_use_fixture("desktop");
    CHECK_INT(nx_platform_profile_read(&pp), NX_ERR_NOT_FOUND);
    CHECK_INT(pp.choice_count, 0);
    CHECK_INT(nx_platform_profile_read(NULL), NX_ERR_INVALID);
}

static void test_state_helpers(void)
{
    nx_power_state st;

    memset(&st, 0, sizeof(st));
    st.available[0] = NX_PROFILE_BALANCED;
    st.available[1] = NX_PROFILE_POWER_SAVER;
    st.available_count = 2;
    CHECK(nx_power_state_offers(&st, NX_PROFILE_BALANCED));
    CHECK(nx_power_state_offers(&st, NX_PROFILE_POWER_SAVER));
    CHECK(!nx_power_state_offers(&st, NX_PROFILE_PERFORMANCE)); /* not offered here */
    CHECK(!nx_power_state_offers(NULL, NX_PROFILE_BALANCED));
}

static void test_backend(void)
{
    nx_power_state st;

    CHECK_INT(nx_power_set_profile(NX_PROFILE_UNKNOWN),
              nx_power_backend_built() ? NX_ERR_INVALID : NX_ERR_UNSUPPORTED);
    CHECK_INT(nx_power_get_state(NULL),
              nx_power_backend_built() ? NX_ERR_INVALID : NX_ERR_UNSUPPORTED);
    if (!nx_power_backend_built()) {
        /* Without sd-bus the failure must be explicit, never a fake success. */
        CHECK_INT(nx_power_get_state(&st), NX_ERR_UNSUPPORTED);
        CHECK_INT(nx_power_set_profile(NX_PROFILE_BALANCED), NX_ERR_UNSUPPORTED);
    }
}

int main(int argc, char **argv)
{
    int rc = nx_test_init(argc, argv);

    if (rc)
        return rc;
    test_profile_names();
    test_platform_mapping();
    test_platform_profile_read();
    test_state_helpers();
    test_backend();
    return nx_test_finish("test_power");
}
