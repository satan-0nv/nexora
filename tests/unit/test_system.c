/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "nexora/system.h"
#include "nx_test.h"

static void test_collect(void)
{
    nx_system_info info;

    nx_test_use_fixture("laptop");
    CHECK_INT(nx_system_info_collect(&info), NX_OK);
    CHECK_STR(info.os_name, "Arch Linux");
    CHECK_STR(info.os_id, "arch");
    CHECK_STR(info.kernel, "6.12.1-arch1-1");
    CHECK_STR(info.hostname, "nexora-laptop");
    CHECK_INT(info.uptime_s, 3725);
    CHECK_STR(info.sys_vendor, "LENOVO");
    CHECK_STR(info.product_name, "ThinkPad X1");
    CHECK_INT(info.chassis_type, 10);
    CHECK(nx_chassis_is_portable(info.chassis_type));
    CHECK_STR(nx_chassis_name(info.chassis_type), "Notebook");

    /* Desktop fixture has no DMI, no uptime and no hostname. */
    nx_test_use_fixture("desktop");
    CHECK_INT(nx_system_info_collect(&info), NX_OK);
    CHECK_STR(info.os_name, "Arch \"Test\" Linux"); /* escaped quotes unescaped */
    CHECK_INT(info.uptime_s, -1);
    CHECK_INT(info.chassis_type, -1);
    CHECK_STR(info.product_name, "");
    CHECK(!nx_chassis_is_portable(info.chassis_type));

    /* ARM board: no DMI, the device tree gives the product name. */
    nx_test_use_fixture("arm-board");
    CHECK_INT(nx_system_info_collect(&info), NX_OK);
    CHECK_STR(info.product_name, "Raspberry Pi 4 Model B Rev 1.4");
    CHECK_STR(info.sys_vendor, "");

    nx_test_use_fixture("bare");
    CHECK_INT(nx_system_info_collect(&info), NX_OK);
    CHECK_STR(info.os_name, "");
    CHECK_INT(nx_system_info_collect(NULL), NX_ERR_INVALID);
}

static void test_os_release(void)
{
    char buf[64];
    char path[1024];

    snprintf(path, sizeof(path), "%s/laptop/etc/os-release", nx_test_fixtures_root);
    CHECK_INT(nx_os_release_get(path, "ID", buf, sizeof(buf)), NX_OK);
    CHECK_STR(buf, "arch");
    CHECK_INT(nx_os_release_get(path, "NAME", buf, sizeof(buf)), NX_OK);
    CHECK_STR(buf, "Arch Linux"); /* quotes removed */
    /* "ID" must not match "ID_LIKE" or a key that merely starts with it. */
    CHECK_INT(nx_os_release_get(path, "I", buf, sizeof(buf)), NX_ERR_NOT_FOUND);
    CHECK_INT(nx_os_release_get(path, "VERSION", buf, sizeof(buf)), NX_ERR_NOT_FOUND);
    CHECK_INT(nx_os_release_get("does/not/exist", "ID", buf, sizeof(buf)), NX_ERR_NOT_FOUND);
    CHECK_INT(nx_os_release_get(path, "NAME", buf, 4), NX_OK);
    CHECK_STR(buf, "Arc"); /* truncated, still terminated */
}

static void test_chassis(void)
{
    CHECK(nx_chassis_is_portable(9));
    CHECK(nx_chassis_is_portable(31));
    CHECK(!nx_chassis_is_portable(3));
    CHECK(!nx_chassis_is_portable(0));
    CHECK_STR(nx_chassis_name(3), "Desktop");
    CHECK_STR(nx_chassis_name(0), "Unknown");
    CHECK_STR(nx_chassis_name(255), "Unknown");
    CHECK_STR(nx_chassis_name(-5), "Unknown");
}

int main(int argc, char **argv)
{
    int rc = nx_test_init(argc, argv);

    if (rc)
        return rc;
    test_collect();
    test_os_release();
    test_chassis();
    return nx_test_finish("test_system");
}
