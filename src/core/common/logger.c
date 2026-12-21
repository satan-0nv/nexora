/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "nexora/logger.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static nx_log_level g_level = NX_LOG_WARN;

static const char *const level_names[] = {
    [NX_LOG_ERROR] = "error",
    [NX_LOG_WARN] = "warn",
    [NX_LOG_INFO] = "info",
    [NX_LOG_DEBUG] = "debug",
};

void nx_log_set_level(nx_log_level level)
{
    if (level >= NX_LOG_ERROR && level <= NX_LOG_DEBUG)
        g_level = level;
}

nx_log_level nx_log_get_level(void)
{
    return g_level;
}

int nx_log_level_parse(const char *text, nx_log_level *out)
{
    if (!text || !out)
        return -1;
    for (size_t i = 0; i < sizeof(level_names) / sizeof(level_names[0]); i++) {
        if (strcmp(text, level_names[i]) == 0) {
            *out = (nx_log_level)i;
            return 0;
        }
    }
    return -1;
}

void nx_log_init_from_env(void)
{
    const char *env = getenv("NEXORA_LOG_LEVEL");
    nx_log_level level;

    if (!env || !*env)
        return;
    if (nx_log_level_parse(env, &level) == 0)
        nx_log_set_level(level);
    else
        nx_warn("ignoring unknown NEXORA_LOG_LEVEL '%s'", env);
}

void nx_log(nx_log_level level, const char *fmt, ...)
{
    va_list ap;

    if (level > g_level || level < NX_LOG_ERROR)
        return;
    fprintf(stderr, "nexora: %s: ", level_names[level]);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}
