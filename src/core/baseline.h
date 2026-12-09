#pragma once

#include "core/context.h"

namespace pvrmine {

// Queries the physical device behind `dev` and writes:
//   - a compact human summary to logcat/stderr
//   - <log_dir>/pvrmine-baseline-<serial>.json with the full capability matrix
// Safe to call once per physical device; repeated calls are deduplicated.
void capture_baseline(DeviceCtx* dev);

// Returns a stable id for a physical device (used to avoid duplicate files).
uint64_t baseline_physical_id(VkPhysicalDevice physical);

}  // namespace pvrmine
