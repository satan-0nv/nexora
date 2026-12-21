/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef NEXORA_LOGGER_H
#define NEXORA_LOGGER_H

#if defined(__GNUC__) || defined(__clang__)
#define NX_PRINTF(fmt_idx, args_idx) __attribute__((format(printf, fmt_idx, args_idx)))
#else
#define NX_PRINTF(fmt_idx, args_idx)
#endif

typedef enum {
    NX_LOG_ERROR = 0,
    NX_LOG_WARN = 1,
    NX_LOG_INFO = 2,
    NX_LOG_DEBUG = 3,
} nx_log_level;

void nx_log_set_level(nx_log_level level);
nx_log_level nx_log_get_level(void);

/* Accepts "error", "warn", "info", "debug" (case-sensitive). Returns 0 on success. */
int nx_log_level_parse(const char *text, nx_log_level *out);

/* Reads NEXORA_LOG_LEVEL; unknown values are ignored with a warning. */
void nx_log_init_from_env(void);

/* Writes "nexora: <level>: message" to stderr when level is enabled. */
void nx_log(nx_log_level level, const char *fmt, ...) NX_PRINTF(2, 3);

#define nx_error(...) nx_log(NX_LOG_ERROR, __VA_ARGS__)
#define nx_warn(...) nx_log(NX_LOG_WARN, __VA_ARGS__)
#define nx_info(...) nx_log(NX_LOG_INFO, __VA_ARGS__)
#define nx_debug(...) nx_log(NX_LOG_DEBUG, __VA_ARGS__)

#endif /* NEXORA_LOGGER_H */
