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

  // M2: swapchain surface format shaping. `surface_format_hide` removes the
  // competing 8-bit BGRA/RGBA variant from vkGetPhysicalDeviceSurfaceFormats*.
  // Reordering alone is not enough because DXVK picks the first entry of its
  // own DXGI preference list that is still reported as supported.
  bool surface_format_set = false;
  VkFormat surface_format = VK_FORMAT_UNDEFINED;
  bool surface_format_hide = true;

  // M2: fragment-shader output swizzle. out.r = in.comp[0], etc. Values 0..3
  // select R,G,B,A; a swizzle entry of 4 forces 1.0 and 5 forces 0.0.
  bool shader_swizzle_set = false;
  uint8_t shader_swizzle[4] = {0, 1, 2, 3};
  uint64_t shader_swizzle_hash = 0;  // 0 = use the DXVK present-shader signature
  bool shader_swizzle_all = false;   // patch every vec4 fragment output

  // M2: device extensions that must not be reported to the application. DXVK
  // picks modern code paths from this list, so hiding one extension is a
  // reversible way to fall back to an older path.
  std::vector<std::string> mask_extensions;

  // M2: dump the presented swapchain image at this 1-based present index to a
  // PPM file. 0 disables the dump and leaves swapchain usage untouched.
  // M3.2 adds a list (`PVRMINE_DUMP_FRAMES=300,1200,2400`) so one run can
  // capture several moments, e.g. warning screen and gameplay.
  uint32_t dump_frame = 0;
  std::vector<uint32_t> dump_frames;
  bool dump_add_transfer = true;

  // M3: draw/pipeline instrumentation. Draw summaries are aggregated per
  // pipeline and flushed on present, so overhead stays bounded.
  bool log_pipelines = true;
  bool log_draws = true;
  bool log_views = true;
  bool log_bindings = true;

  // M3: device features (by Vulkan field name) hidden from
  // vkGetPhysicalDeviceFeatures2, e.g. "shaderDrawParameters,shaderClipDistance".
  // DXVK picks shader variants from these bits, so masking one is a reversible
  // way to force a fallback variant.
  std::vector<std::string> mask_features;

  // M3.2 rendering fallbacks / diagnostics (default off). They patch pipeline
  // state only; PVRMINE_DISABLE=1 makes them inert like every other quirk.
  //   force_cull_none  - draw both faces (tests winding/culling loss)
  //   force_wireframe  - polygonMode LINE (tests "drawn but not shaded")
  //   force_opaque     - disable blending (tests transparent-pass loss)
  //   force_front_face - 0 keep, 1 clockwise, 2 counter-clockwise
  //   force_no_stencil - stencilTestEnable=false (tests stencil masking)
  //   force_depth_always - depthTest on + compare ALWAYS (tests depth loss)
  bool force_cull_none = false;
  bool force_wireframe = false;
  bool force_opaque = false;
  int force_front_face = 0;
  bool force_no_stencil = false;
  bool force_depth_always = false;

  // M3.3 diagnostics (default off unless noted).
  //   log_descriptors   - emit `descriptor/update` for sampled-image writes
  //                       (texture format/view/layout of character draws).
  //   log_indirect_args - read host-visible indirect buffers at draw time and
  //                       attach indexCount/instanceCount to `draw/summary`.
  bool log_descriptors = false;
  bool log_indirect_args = true;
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

// M2 helpers. All are pure so host tests can cover them without a GPU.
bool parse_format_name(const char* text, VkFormat* out);
bool parse_swizzle(const char* text, uint8_t out[4]);
// True when surface format `format` must be kept in the list reported to the
// application. With the quirk disabled this is always true.
bool keep_surface_format(const Quirks& q, VkFormat format);
// True for the explicitly requested format or its sRGB/non-sRGB counterpart.
bool surface_format_is_preferred(const Quirks& q, VkFormat format);
bool is_extension_masked(const Quirks& q, const char* name);
bool is_feature_masked(const Quirks& q, const char* name);

// M3.2 helpers. `should_dump_frame` returns true for any configured dump
// trigger; `parse_u32_list` accepts "1,300,1200" (whitespace tolerated).
bool should_dump_frame(const Quirks& q, uint64_t present_index);
bool parse_u32_list(const char* text, std::vector<uint32_t>* out);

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

  if (const char* fmt = std::getenv("PVRMINE_SURFACE_FORMAT")) {
    VkFormat parsed = VK_FORMAT_UNDEFINED;
    if (parse_format_name(fmt, &parsed)) {
      q.surface_format_set = true;
      q.surface_format = parsed;
    }
  }
  q.surface_format_hide = env_flag_or("PVRMINE_SURFACE_FORMAT_HIDE", true);

  if (const char* swizzle = std::getenv("PVRMINE_SHADER_SWIZZLE")) {
    uint8_t comp[4] = {0, 1, 2, 3};
    if (parse_swizzle(swizzle, comp)) {
      q.shader_swizzle_set = true;
      std::memcpy(q.shader_swizzle, comp, sizeof(comp));
    }
  }
  if (const char* hash = std::getenv("PVRMINE_SWIZZLE_HASH")) {
    if (*hash) q.shader_swizzle_hash = std::strtoull(hash, nullptr, 0);
  }
  q.shader_swizzle_all = env_flag_or("PVRMINE_SWIZZLE_ALL", false);

  if (const char* masked = std::getenv("PVRMINE_MASK_EXT")) {
    std::string list(masked);
    size_t start = 0;
    while (start <= list.size()) {
      const size_t comma = list.find(',', start);
      std::string item = list.substr(start, comma == std::string::npos ? std::string::npos
                                                                       : comma - start);
      while (!item.empty() && (item.front() == ' ' || item.front() == '\t')) item.erase(0, 1);
      while (!item.empty() &&
             (item.back() == ' ' || item.back() == '\t' || item.back() == '\r' ||
              item.back() == '\n')) {
        item.pop_back();
      }
      if (!item.empty()) q.mask_extensions.push_back(item);
      if (comma == std::string::npos) break;
      start = comma + 1;
    }
  }

  if (const char* frames = std::getenv("PVRMINE_DUMP_FRAMES")) {
    parse_u32_list(frames, &q.dump_frames);
  }
  if (const char* frame = std::getenv("PVRMINE_DUMP_FRAME")) {
    char* end = nullptr;
    const unsigned long value = std::strtoul(frame, &end, 10);
    if (end && end != frame) {
      q.dump_frame = static_cast<uint32_t>(value);
      if (q.dump_frame && q.dump_frames.empty()) q.dump_frames.push_back(q.dump_frame);
    }
  }
  q.dump_add_transfer = env_flag_or("PVRMINE_DUMP_ADD_TRANSFER", true);

  q.log_pipelines = env_flag_or("PVRMINE_LOG_PIPELINES", true);
  q.log_draws = env_flag_or("PVRMINE_LOG_DRAWS", true);
  q.log_views = env_flag_or("PVRMINE_LOG_VIEWS", true);
  q.log_bindings = env_flag_or("PVRMINE_LOG_BINDINGS", true);

  q.force_cull_none = env_flag_or("PVRMINE_FORCE_CULL_NONE", false);
  q.force_wireframe = env_flag_or("PVRMINE_FORCE_WIREFRAME", false);
  q.force_opaque = env_flag_or("PVRMINE_FORCE_OPAQUE", false);
  q.force_no_stencil = env_flag_or("PVRMINE_FORCE_NO_STENCIL", false);
  q.force_depth_always = env_flag_or("PVRMINE_FORCE_DEPTH_ALWAYS", false);
  q.log_descriptors = env_flag_or("PVRMINE_LOG_DESCRIPTORS", false);
  q.log_indirect_args = env_flag_or("PVRMINE_LOG_INDIRECT_ARGS", true);
  if (const char* face = std::getenv("PVRMINE_FORCE_FRONT_FACE")) {
    if (!std::strcmp(face, "cw")) {
      q.force_front_face = 1;
    } else if (!std::strcmp(face, "ccw")) {
      q.force_front_face = 2;
    }
  }

  if (const char* masked = std::getenv("PVRMINE_MASK_FEATURES")) {
    std::string list(masked);
    size_t start = 0;
    while (start <= list.size()) {
      const size_t comma = list.find(',', start);
      std::string item = list.substr(start, comma == std::string::npos ? std::string::npos
                                                                       : comma - start);
      while (!item.empty() && (item.front() == ' ' || item.front() == '\t')) item.erase(0, 1);
      while (!item.empty() &&
             (item.back() == ' ' || item.back() == '\t' || item.back() == '\r' ||
              item.back() == '\n')) {
        item.pop_back();
      }
      if (!item.empty()) q.mask_features.push_back(item);
      if (comma == std::string::npos) break;
      start = comma + 1;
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
