// SPDX-License-Identifier: BSD-3-Clause
// Keeps $XDG_STATE_HOME/omarchy-canvas/glasses-time.tsv: how long the XREAL glasses were
// connected and in use each day (format in glasses_time_log.hpp).
#pragma once

namespace omarchy::canvas {

void installGlassesTime();
// Counts the time up to now and writes the file.
void removeGlassesTime();

}  // namespace omarchy::canvas
