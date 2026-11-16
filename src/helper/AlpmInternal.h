// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <alpm.h>

#include <cstdlib>

namespace Wrangler::Alpm
{
// alpm_trans_prepare() and alpm_trans_commit() hand back a list the caller owns, whose element type depends on
// the error. Free it accordingly. An error this does not know is left alone: leaking a little is better than
// freeing something as the wrong type.
inline void freeTransData(alpm_errno_t err, alpm_list_t *data)
{
    if (!data) {
        return;
    }
    switch (err) {
    case ALPM_ERR_UNSATISFIED_DEPS:
        alpm_list_free_inner(data, [](void *p) { alpm_depmissing_free(static_cast<alpm_depmissing_t *>(p)); });
        break;
    case ALPM_ERR_CONFLICTING_DEPS:
        alpm_list_free_inner(data, [](void *p) { alpm_conflict_free(static_cast<alpm_conflict_t *>(p)); });
        break;
    case ALPM_ERR_FILE_CONFLICTS:
        alpm_list_free_inner(data, [](void *p) { alpm_fileconflict_free(static_cast<alpm_fileconflict_t *>(p)); });
        break;
    case ALPM_ERR_PKG_INVALID_ARCH:
    case ALPM_ERR_PKG_INVALID:
    case ALPM_ERR_PKG_INVALID_CHECKSUM:
    case ALPM_ERR_PKG_INVALID_SIG:
        alpm_list_free_inner(data, std::free);
        break;
    default:
        return;
    }
    alpm_list_free(data);
}
} // namespace Wrangler::Alpm
