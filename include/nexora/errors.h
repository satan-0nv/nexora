/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef NEXORA_ERRORS_H
#define NEXORA_ERRORS_H

/*
 * Status codes shared by every NEXORA component.
 *
 * NX_ERR_NOT_FOUND is not a failure of the tool: it means the attribute,
 * device or service does not exist on this machine (no battery, no
 * power-profiles-daemon, ...). Callers report it as "not available".
 */
typedef enum {
    NX_OK = 0,
    NX_ERR_NOT_FOUND = -1,
    NX_ERR_ACCESS = -2,
    NX_ERR_IO = -3,
    NX_ERR_PARSE = -4,
    NX_ERR_NOMEM = -5,
    NX_ERR_INVALID = -6,
    NX_ERR_UNSUPPORTED = -7,
    NX_ERR_BUS = -8,
} nx_status;

/* Human readable, never NULL. */
const char *nx_strerror(nx_status status);

/* Maps an errno value (ENOENT, EACCES, ...) to a NEXORA status. */
nx_status nx_status_from_errno(int err);

#endif /* NEXORA_ERRORS_H */
