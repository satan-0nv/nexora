/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "nexora/errors.h"

#include <errno.h>

const char *nx_strerror(nx_status status)
{
    switch (status) {
    case NX_OK:
        return "success";
    case NX_ERR_NOT_FOUND:
        return "not available on this system";
    case NX_ERR_ACCESS:
        return "permission denied";
    case NX_ERR_IO:
        return "input/output error";
    case NX_ERR_PARSE:
        return "unexpected data format";
    case NX_ERR_NOMEM:
        return "out of memory";
    case NX_ERR_INVALID:
        return "invalid argument";
    case NX_ERR_UNSUPPORTED:
        return "not supported";
    case NX_ERR_BUS:
        return "D-Bus communication failed";
    }
    return "unknown error";
}

nx_status nx_status_from_errno(int err)
{
    switch (err) {
    case 0:
        return NX_OK;
    case ENOENT:
    case ENOTDIR:
    case ENODEV:
    case ENXIO:
        return NX_ERR_NOT_FOUND;
    case EACCES:
    case EPERM:
        return NX_ERR_ACCESS;
    case ENOMEM:
        return NX_ERR_NOMEM;
    case EINVAL:
        return NX_ERR_INVALID;
#ifdef EOPNOTSUPP
    case EOPNOTSUPP:
        return NX_ERR_UNSUPPORTED;
#endif
#if defined(ENOTSUP) && (!defined(EOPNOTSUPP) || ENOTSUP != EOPNOTSUPP)
    case ENOTSUP:
        return NX_ERR_UNSUPPORTED;
#endif
    default:
        return NX_ERR_IO;
    }
}
