/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <errno.h>

#include "nexora/errors.h"
#include "nexora/logger.h"
#include "nx_test.h"

static void test_errors(void)
{
    CHECK_STR(nx_strerror(NX_OK), "success");
    CHECK(nx_strerror(NX_ERR_ACCESS)[0] != '\0');
    CHECK(nx_strerror((nx_status)-999)[0] != '\0'); /* never NULL, even for garbage */
    CHECK_INT(nx_status_from_errno(0), NX_OK);
    CHECK_INT(nx_status_from_errno(ENOENT), NX_ERR_NOT_FOUND);
    CHECK_INT(nx_status_from_errno(EACCES), NX_ERR_ACCESS);
    CHECK_INT(nx_status_from_errno(EPERM), NX_ERR_ACCESS);
    CHECK_INT(nx_status_from_errno(ENOMEM), NX_ERR_NOMEM);
    CHECK_INT(nx_status_from_errno(EIO), NX_ERR_IO);
}

static void test_logger(void)
{
    nx_log_level level = NX_LOG_ERROR;

    CHECK_INT(nx_log_level_parse("debug", &level), 0);
    CHECK_INT(level, NX_LOG_DEBUG);
    CHECK_INT(nx_log_level_parse("warn", &level), 0);
    CHECK_INT(level, NX_LOG_WARN);
    CHECK_INT(nx_log_level_parse("loud", &level), -1);
    CHECK_INT(level, NX_LOG_WARN); /* untouched on failure */
    CHECK_INT(nx_log_level_parse(NULL, &level), -1);

    nx_log_set_level(NX_LOG_INFO);
    CHECK_INT(nx_log_get_level(), NX_LOG_INFO);
    nx_log_set_level((nx_log_level)42); /* out of range is ignored */
    CHECK_INT(nx_log_get_level(), NX_LOG_INFO);
    nx_log_set_level(NX_LOG_ERROR); /* keep the test output quiet */
}

static void test_strings(void)
{
    char buf[8];
    char text[] = "  \t hello world \n";

    CHECK_STR(nx_trim(text), "hello world");
    nx_strlcpy(buf, "abcdefghij", sizeof(buf));
    CHECK_STR(buf, "abcdefg"); /* truncated and terminated */
    nx_strlcpy(buf, NULL, sizeof(buf));
    CHECK_STR(buf, "");
    CHECK(nx_starts_with("cpu12", "cpu"));
    CHECK(!nx_starts_with("cp", "cpu"));
    CHECK(!nx_starts_with(NULL, "cpu"));
}

static void test_utf8_clean(void)
{
    char valid[] = "Caf\xc3\xa9 \xe2\x82\xac \xf0\x9f\x98\x80"; /* e-acute, euro, emoji */
    char invalid_byte[] = "Caf\xc3\xa9\xff";
    char c1[] = "a\xc2\x9b" "b";                 /* U+009B: 8-bit CSI */
    char truncated[] = "x\xe2\x82";              /* euro sign cut in half */
    char overlong[] = "\xc0\xaf";                 /* overlong '/' */
    char surrogate[] = "\xed\xa0\x80";           /* U+D800 */
    char too_high[] = "\xf4\x90\x80\x80";       /* > U+10FFFF */
    char crlf[] = "a\r\nb";

    nx_clean(valid);
    CHECK_STR(valid, "Caf\xc3\xa9 \xe2\x82\xac \xf0\x9f\x98\x80"); /* untouched */
    nx_clean(invalid_byte);
    CHECK_STR(invalid_byte, "Caf\xc3\xa9?");
    nx_clean(c1);
    CHECK_STR(c1, "a??b");
    nx_clean(truncated);
    CHECK_STR(truncated, "x??");
    nx_clean(overlong);
    CHECK_STR(overlong, "??");
    nx_clean(surrogate);
    CHECK_STR(surrogate, "???");
    nx_clean(too_high);
    CHECK_STR(too_high, "????");
    nx_clean(crlf);
    CHECK_STR(crlf, "a??b");
}

static void test_fgets_line(void)
{
    char line[8];
    FILE *f = tmpfile();

    if (!f) /* not every host allows tmpfile(); the CI hosts do */
        return;
    fputs("ab\n0123456789ABCDEF\nok\n", f);
    fwrite("x\0y\nlast", 1, 8, f);
    rewind(f);

    CHECK(nx_fgets_line(line, sizeof(line), f) != NULL);
    CHECK_STR(line, "ab\n");
    /* A 16-char line is truncated to 7 bytes and the rest is dropped as a whole. */
    CHECK(nx_fgets_line(line, sizeof(line), f) != NULL);
    CHECK_STR(line, "0123456");
    CHECK(nx_fgets_line(line, sizeof(line), f) != NULL);
    CHECK_STR(line, "ok\n"); /* the tail of the long line did not become a line */
    CHECK(nx_fgets_line(line, sizeof(line), f) != NULL);
    CHECK_STR(line, "x?y\n"); /* an embedded NUL neither ends nor swallows the line */
    CHECK(nx_fgets_line(line, sizeof(line), f) != NULL);
    CHECK_STR(line, "last"); /* final line without newline */
    CHECK(nx_fgets_line(line, sizeof(line), f) == NULL);
    fclose(f);
}

static void test_root_and_paths(void)
{
    char path[256];
    char tiny[8];

    nx_set_root("fixtures///");
    CHECK_STR(nx_root(), "fixtures"); /* trailing slashes removed */
    CHECK_INT(nx_path(path, sizeof(path), "/proc/%s", "cpuinfo"), NX_OK);
    CHECK_STR(path, "fixtures/proc/cpuinfo");
    CHECK_INT(nx_path(tiny, sizeof(tiny), "/proc/%s", "cpuinfo"), NX_ERR_INVALID);
    CHECK_INT(nx_path(NULL, 10, "/x"), NX_ERR_INVALID);

    nx_set_root("/");
    CHECK_STR(nx_root(), ""); /* "/" must not become "//proc" */
}

static void test_attributes(void)
{
    char buf[64];
    long long number;
    unsigned long hex;

    nx_test_use_fixture("laptop");
    CHECK_INT(nx_read_attr(buf, sizeof(buf), "/proc/sys/kernel/hostname"), NX_OK);
    CHECK_STR(buf, "nexora-laptop"); /* newline stripped */

    CHECK_INT(nx_read_attr(buf, sizeof(buf), "/proc/does/not/exist"), NX_ERR_NOT_FOUND);
    CHECK_STR(buf, "");

    CHECK_INT(nx_read_attr_ll(&number, "/sys/class/power_supply/BAT0/capacity"), NX_OK);
    CHECK_INT(number, 63);
    CHECK_INT(nx_read_attr_ll(&number, "/sys/class/dmi/id/sys_vendor"), NX_ERR_PARSE);
    CHECK_INT(nx_read_attr_ll(&number, "/nope"), NX_ERR_NOT_FOUND);

    CHECK_INT(nx_read_attr_hex(&hex, "/sys/bus/pci/devices/0000:00:02.0/vendor"), NX_OK);
    CHECK_INT(hex, 0x8086);
    CHECK_INT(nx_read_attr_hex(&hex, "/sys/class/dmi/id/product_name"), NX_ERR_PARSE);

    /* An attribute longer than the buffer is truncated, not rejected. */
    CHECK_INT(nx_read_attr(buf, 5, "/proc/sys/kernel/hostname"), NX_OK);
    CHECK_STR(buf, "nexo");
}

static void test_dirlist(void)
{
    nx_dirlist list;

    nx_test_use_fixture("laptop");
    CHECK_INT(nx_list_dir(&list, "/sys/class/power_supply"), NX_OK);
    CHECK_INT(list.count, 3);
    CHECK_STR(list.names[0], "AC"); /* sorted */
    CHECK_STR(list.names[1], "BAT0");
    CHECK_STR(list.names[2], "hidpp_battery_0");
    nx_dirlist_free(&list);
    CHECK(list.names == NULL);
    nx_dirlist_free(&list); /* freeing twice is harmless */

    CHECK_INT(nx_list_dir(&list, "/sys/nothing"), NX_ERR_NOT_FOUND);
    CHECK(list.names == NULL && list.count == 0);
}

int main(int argc, char **argv)
{
    int rc = nx_test_init(argc, argv);

    if (rc)
        return rc;
    test_errors();
    test_logger();
    test_strings();
    test_utf8_clean();
    test_fgets_line();
    test_root_and_paths();
    test_attributes();
    test_dirlist();
    return nx_test_finish("test_common");
}
