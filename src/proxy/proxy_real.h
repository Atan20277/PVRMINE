#pragma once

#include "vulkan/vulkan.h"

namespace pvrmine {

// Loads the "real" Vulkan implementation without re-entering this proxy.
// Search order:
//   1. PVRMINE_REAL_VULKAN (absolute path recommended)
//   2. <directory of this .so>/libvulkan_real.so
//   3. <directory of this .so>/libvulkan.so.original
//   4. libvulkan_real.so on the loader path
//   5. /system/lib64/libvulkan.so (Android system loader)
//   6. libvulkan.so.1 (desktop/testing)
void ensure_real_loaded();

bool real_ready();
bool real_is_icd();
const char* real_path();

PFN_vkGetInstanceProcAddr real_gipa();
void* real_symbol(const char* name);
void* real_icd_gpdpa(VkInstance instance, const char* name);

}  // namespace pvrmine
