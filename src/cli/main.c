/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include <string.h>

#include "cli.h"
#include "nexora/config.h"
#include "nexora/logger.h"

static void usage(FILE *out)
{
    fputs("nexora " NX_VERSION "\n"
          "Usage: nexora [-v] <command> [options]\n"
          "\n"
          "Commands:\n"
          "  hardware [--json]            CPU, memory, GPU, PCI devices, battery, AC\n"
          "  system [--json]              OS, kernel, machine model\n"
          "  performance [status|auto|balanced|performance|power-saver]\n"
          "                               Show or change the power profile\n"
          "  version                      Print the version\n"
          "\n"
          "Options:\n"
          "  -v    more logging (repeat for debug); NEXORA_LOG_LEVEL also works\n"
          "  -h    this help\n"
          "\n"
          "Set NEXORA_SYSROOT to read /proc and /sys from another directory.\n",
          out);
}

void cli_json_string(const char *text)
{
    putchar('"');
    for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
        switch (*p) {
        case '"':
            fputs("\\\"", stdout);
            break;
        case '\\':
            fputs("\\\\", stdout);
            break;
        case '\n':
            fputs("\\n", stdout);
            break;
        case '\t':
            fputs("\\t", stdout);
            break;
        default:
            if (*p < 0x20)
                printf("\\u%04x", *p);
            else
                putchar(*p);
        }
    }
    putchar('"');
}

static int finish(int rc)
{
    /* A full disk or closed pipe must not look like success. */
    if (fflush(stdout) != 0 || ferror(stdout)) {
        fputs("nexora: cannot write to standard output\n", stderr);
        return rc ? rc : 1;
    }
    return rc;
}

int main(int argc, char **argv)
{
    int first = 1;

    nx_log_init_from_env();
    while (first < argc && argv[first][0] == '-' && argv[first][1] == 'v') {
        const char *flags = argv[first] + 1;

        for (; *flags == 'v'; flags++) {
            nx_log_level next = nx_log_get_level() < NX_LOG_DEBUG ? nx_log_get_level() + 1
                                                                   : NX_LOG_DEBUG;

            nx_log_set_level(next);
        }
        if (*flags != '\0') {
            usage(stderr);
            return 2;
        }
        first++;
    }
    if (first >= argc) {
        usage(stderr);
        return 2;
    }

    argc -= first;
    argv += first;
    if (strcmp(argv[0], "hardware") == 0)
        return finish(cmd_hardware(argc, argv));
    if (strcmp(argv[0], "system") == 0)
        return finish(cmd_system(argc, argv));
    if (strcmp(argv[0], "performance") == 0)
        return finish(cmd_performance(argc, argv));
    if (strcmp(argv[0], "version") == 0) {
        puts("nexora " NX_VERSION);
        return 0;
    }
    if (strcmp(argv[0], "-h") == 0 || strcmp(argv[0], "--help") == 0 ||
        strcmp(argv[0], "help") == 0) {
        usage(stdout);
        return 0;
    }
    fprintf(stderr, "nexora: unknown command '%s'\n\n", argv[0]);
    usage(stderr);
    return 2;
}
