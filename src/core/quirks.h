#pragma once

#include "vulkan/vulkan.h"

#include <cstdint>
#include <string>
#include <vector>

namespace pvrmine {

// M1 runtime quirks. Everything here is opt-out/pass-through: with
// PVRMINE_DISABLE=1 the config is `enabled == false` and no hook rewrites a
// single byte of driver output.
struct Quirks {
  bool enabled = true;

  // Rewrite the absurd PowerVR/Vortek limits (UINT32_MAX descriptor counts,
  // 8 GiB single allocation) into values a desktop driver would report.
  bool clamp_limits = true;

  // Advertise VK_EXT_memory_budget and synthesise heapBudget/heapUsage.
  bool memory_budget = true;

  // Report bufferDeviceAddress=false so DXVK avoids the BDA path that has
  // been seen faulting inside vkQueueSubmit on PowerVR.
  bool mask_bda = false;

  // Optional override for VkSwapchainCreateInfoKHR::presentMode.
  bool present_mode_set = false;
  VkPresentModeKHR present_mode = VK_PRESENT_MODE_FIFO_KHR;
};

// Parsed once from PVRMINE_* environment variables.
const Quirks& quirks();

// Test hook; replaces the process-wide config.
void set_quirks_for_test(const Quirks& config);

// Upper bounds chosen to be far above anything a mobile title needs while
// staying below the point where DXVK's size arithmetic overflows.
constexpr uint32_t kMaxDescriptorCount = 65535u;
constexpr VkDeviceSize kMaxMemoryAllocationSize = 1ull << 30;   // 1 GiB
constexpr VkDeviceSize kMaxBufferRange = 1ull << 28;            // 256 MiB

// Lower-only clamps. Every field that changed is appended to `changes` as
// "name: old -> new".
void clamp_device_limits(VkPhysicalDeviceLimits& limits, std::vector<std::string>* changes);
void clamp_maintenance3(VkPhysicalDeviceMaintenance3Properties& props,
                        std::vector<std::string>* changes);

// True when the extension should be appended to the driver's list.
bool synthesize_device_extension(const char* name);

// The synthetic extension list (empty when the quirk is disabled). Built on
// demand: device enumeration happens only during startup, and this keeps the
// result consistent with the current config in tests.
std::vector<VkExtensionProperties> synthetic_device_extensions();

// Device creation must not forward a synthesised extension to the real driver:
// the real BXM driver does not implement VK_EXT_memory_budget and would fail
// vkCreateDevice with VK_ERROR_EXTENSION_NOT_PRESENT. The loader has already
// validated the app's request against our synthetic list, so we remove only
// the names we invented and pass everything else through untouched.
struct DeviceCreateInfoFilter {
  VkDeviceCreateInfo info{};
  std::vector<const char*> names;
  bool changed = false;
};

const VkDeviceCreateInfo* filter_synthetic_device_extensions(const VkDeviceCreateInfo* create_info,
                                                             DeviceCreateInfoFilter* storage);

// Chooses the present mode actually passed to the driver. `rewritten` is set
// when the result differs from `requested`.
VkPresentModeKHR choose_present_mode(VkPresentModeKHR requested, const VkPresentModeKHR* available,
                                     uint32_t count, bool* rewritten);

}  // namespace pvrmine

#include <cstdlib>
#include <cstring>
#include <mutex>

namespace pvrmine {
namespace detail {

inline bool env_is_set(const char* name) {
  const char* v = std::getenv(name);
  return v && *v && std::strcmp(v, "0") != 0;
}

inline bool env_flag_or(const char* name, bool fallback) {
  const char* v = std::getenv(name);
  if (!v || !*v) return fallback;
  if (!std::strcmp(v, "0") || !std::strcmp(v, "false") || !std::strcmp(v, "off")) return false;
  return true;
}

inline Quirks load_quirks() {
  Quirks q;
  const char* disable = std::getenv("PVRMINE_DISABLE");
  q.enabled = !(disable && !std::strcmp(disable, "1"));
  if (!q.enabled) return q;

  q.clamp_limits = env_flag_or("PVRMINE_CLAMP_LIMITS", true);
  q.memory_budget = env_flag_or("PVRMINE_MEMORY_BUDGET", true);
  q.mask_bda = env_flag_or("PVRMINE_MASK_BDA", false);

  if (const char* mode = std::getenv("PVRMINE_PRESENT_MODE")) {
    if (!std::strcmp(mode, "fifo")) {
      q.present_mode_set = true;
      q.present_mode = VK_PRESENT_MODE_FIFO_KHR;
    } else if (!std::strcmp(mode, "immediate")) {
      q.present_mode_set = true;
      q.present_mode = VK_PRESENT_MODE_IMMEDIATE_KHR;
    } else if (!std::strcmp(mode, "mailbox")) {
      q.present_mode_set = true;
      q.present_mode = VK_PRESENT_MODE_MAILBOX_KHR;
    }
  }
  return q;
}

inline std::mutex& quirks_mutex() {
  static std::mutex mutex;
  return mutex;
}

inline Quirks& quirks_storage() {
  static Quirks config = load_quirks();
  return config;
}

}  // namespace detail

inline const Quirks& quirks() {
  std::lock_guard<std::mutex> lock(detail::quirks_mutex());
  return detail::quirks_storage();
}

inline void set_quirks_for_test(const Quirks& config) {
  std::lock_guard<std::mutex> lock(detail::quirks_mutex());
  detail::quirks_storage() = config;
}

}  // namespace pvrmine
