// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "containers/ContainerEngine.h"
#include "jobs/Job.h"

namespace Wrangler
{
// Removes images, containers or volumes with the engine's own rm command, never with force: whatever is in use is
// refused, and the refusal is shown. A dry run only logs the command.
Job *makeContainerRemovalJob(const ContainerEngine &engine, ContainerObject::Type type, const QStringList &ids,
                             bool dryRun);
} // namespace Wrangler
