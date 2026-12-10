#include "common/json.h"
#include "core/format.h"
#include "core/hooks.h"
#include "core/quirks.h"
#include "core/spirv.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace pvrmine;

namespace {

int g_failures = 0;

void check(bool condition, const char* what) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", what);
  ++g_failures;
}

void check_equal(const std::string& actual, const std::string& expected, const char* what) {
  if (actual == expected) return;
  std::fprintf(stderr, "FAIL: %s\n  expected: %s\n  actual:   %s\n", what, expected.c_str(),
               actual.c_str());
  ++g_failures;
}

std::vector<uint32_t> make_spirv() {
  std::vector<uint32_t> words;
  words.push_back(0x07230203);  // magic
  words.push_back(0x00010000);  // version 1.0
  words.push_back(0);           // generator
  words.push_back(2);           // bound
  words.push_back(0);           // schema
  words.push_back((2u << 16) | 17u);  // OpCapability
  words.push_back(1u);                // Shader
  words.push_back((2u << 16) | 17u);  // OpCapability
  words.push_back(11u);               // Int64
  // OpEntryPoint Fragment id=1 "main"
  words.push_back((5u << 16) | 15u);
  words.push_back(4u);  // ExecutionModel Fragment
  words.push_back(1u);  // id
  words.push_back(static_cast<uint32_t>('m') | (static_cast<uint32_t>('a') << 8) |
                  (static_cast<uint32_t>('i') << 16) | (static_cast<uint32_t>('n') << 24));
  words.push_back(0u);
  return words;
}

void test_json() {
  check_equal(json_escape("a\"b\\c\n"), "a\\\"b\\\\c\\n", "json_escape");
  check_equal(json_string("x"), "\"x\"", "json_string");
  check_equal(json_bool(true), "true", "json_bool");
  check_equal(json_u32(42), "42", "json_u32");
  check_equal(json_u64(1ull << 40), "1099511627776", "json_u64");
  const std::string values[] = {"1", "2", "3"};
  check_equal(json_array(values, 3), "[1,2,3]", "json_array");
}

void test_formats() {
  check_equal(format_name(VK_FORMAT_B8G8R8A8_UNORM), "VK_FORMAT_B8G8R8A8_UNORM", "format_name BGRA8");
  check_equal(format_name(VK_FORMAT_D24_UNORM_S8_UINT), "VK_FORMAT_D24_UNORM_S8_UINT", "format_name D24S8");
  check_equal(format_name(VK_FORMAT_B10G11R11_UFLOAT_PACK32),
              "VK_FORMAT_B10G11R11_UFLOAT_PACK32", "format_name R11G11B10");
  check_equal(format_name(VK_FORMAT_G8_B8R8_2PLANE_420_UNORM),
              "VK_FORMAT_G8_B8R8_2PLANE_420_UNORM", "format_name NV12");
  check_equal(tiling_name(VK_IMAGE_TILING_OPTIMAL), "OPTIMAL", "tiling_name");
  check_equal(sample_count_name(VK_SAMPLE_COUNT_4_BIT), "4x", "sample_count_name");
}

void test_quirks() {
  Quirks q;
  q.enabled = true;
  q.clamp_limits = true;
  q.memory_budget = true;
  q.mask_bda = false;
  q.present_mode_set = false;
  set_quirks_for_test(q);

  check(synthesize_device_extension("VK_EXT_memory_budget"), "quirks advertise memory_budget");
  check(!synthesize_device_extension("VK_EXT_memory_priority"),
        "quirks do not advertise unsupported memory_priority");
  check(!synthesize_device_extension("VK_KHR_swapchain"), "quirks leave real extensions alone");
  const auto synthetic = synthetic_device_extensions();
  check(synthetic.size() == 1, "one synthetic extension");
  check(std::strcmp(synthetic[0].extensionName, "VK_EXT_memory_budget") == 0,
        "synthetic extension name");

  // The synthetic name must be stripped before vkCreateDevice reaches the real
  // driver, otherwise the driver rejects the whole device.
  const char* enabled[] = {"VK_KHR_swapchain", "VK_EXT_memory_budget"};
  VkDeviceCreateInfo ci{};
  ci.enabledExtensionCount = 2;
  ci.ppEnabledExtensionNames = enabled;
  DeviceCreateInfoFilter filtered;
  const VkDeviceCreateInfo* effective = filter_synthetic_device_extensions(&ci, &filtered);
  check(effective != &ci, "filter rewrites create info when synthetic is enabled");
  check(effective->enabledExtensionCount == 1, "filter drops synthetic extension");
  check(std::strcmp(effective->ppEnabledExtensionNames[0], "VK_KHR_swapchain") == 0,
        "filter keeps real extension");

  const char* enabled_real[] = {"VK_KHR_swapchain"};
  VkDeviceCreateInfo ci_real{};
  ci_real.enabledExtensionCount = 1;
  ci_real.ppEnabledExtensionNames = enabled_real;
  DeviceCreateInfoFilter filtered_real;
  check(filter_synthetic_device_extensions(&ci_real, &filtered_real) == &ci_real,
        "filter leaves a real-only extension list untouched");

  VkPhysicalDeviceLimits limits{};
  limits.maxPerStageDescriptorSampledImages = 0xffffffffu;
  limits.maxPerStageDescriptorStorageImages = 0xffffffffu;
  limits.maxDescriptorSetSampledImages = 0xffffffffu;
  limits.maxStorageBufferRange = 0xffffffffu;
  std::vector<std::string> changes;
  clamp_device_limits(limits, &changes);
  check(limits.maxPerStageDescriptorSampledImages == kMaxDescriptorCount, "clamp sampled images");
  check(limits.maxPerStageDescriptorStorageImages == kMaxDescriptorCount, "clamp storage images");
  check(limits.maxDescriptorSetSampledImages == kMaxDescriptorCount, "clamp descriptor set");
  check(limits.maxStorageBufferRange == kMaxBufferRange, "clamp storage buffer range");
  check(changes.size() == 4, "clamp reports four changes");

  // Already-sane values are left untouched.
  VkPhysicalDeviceLimits sane{};
  sane.maxPerStageDescriptorSampledImages = 32;
  std::vector<std::string> sane_changes;
  clamp_device_limits(sane, &sane_changes);
  check(sane.maxPerStageDescriptorSampledImages == 32, "sane limit preserved");
  check(sane_changes.empty(), "sane limit reports nothing");

  VkPhysicalDeviceMaintenance3Properties maintenance{};
  maintenance.maxMemoryAllocationSize = 8ull * 1024 * 1024 * 1024;
  std::vector<std::string> maintenance_changes;
  clamp_maintenance3(maintenance, &maintenance_changes);
  check(maintenance.maxMemoryAllocationSize == kMaxMemoryAllocationSize,
        "clamp max memory allocation size");
  check(maintenance_changes.size() == 1, "clamp maintenance reports one change");

  const VkPresentModeKHR available[] = {VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_FIFO_KHR};
  bool rewritten = false;
  q.present_mode_set = true;
  q.present_mode = VK_PRESENT_MODE_FIFO_KHR;
  set_quirks_for_test(q);
  check(choose_present_mode(VK_PRESENT_MODE_IMMEDIATE_KHR, available, 2, &rewritten) ==
            VK_PRESENT_MODE_FIFO_KHR,
        "present mode rewritten to fifo");
  check(rewritten, "present mode rewritten flag");

  q.present_mode = VK_PRESENT_MODE_IMMEDIATE_KHR;
  set_quirks_for_test(q);
  const VkPresentModeKHR fifo_only[] = {VK_PRESENT_MODE_FIFO_KHR};
  rewritten = true;
  check(choose_present_mode(VK_PRESENT_MODE_MAILBOX_KHR, fifo_only, 1, &rewritten) ==
            VK_PRESENT_MODE_FIFO_KHR,
        "present mode falls back to fifo");
  check(rewritten, "present mode fallback flag");

  rewritten = true;
  check(choose_present_mode(VK_PRESENT_MODE_MAILBOX_KHR, nullptr, 0, &rewritten) ==
            VK_PRESENT_MODE_MAILBOX_KHR,
        "present mode untouched without surface list");
  check(!rewritten, "present mode untouched flag");

  q.enabled = false;
  set_quirks_for_test(q);
  check(!synthesize_device_extension("VK_EXT_memory_budget"),
        "disabled quirks do not advertise extensions");
  DeviceCreateInfoFilter filtered_disabled;
  check(filter_synthetic_device_extensions(&ci, &filtered_disabled) == &ci,
        "disabled quirks do not filter extension lists");
  rewritten = true;
  check(choose_present_mode(VK_PRESENT_MODE_MAILBOX_KHR, available, 2, &rewritten) ==
            VK_PRESENT_MODE_MAILBOX_KHR,
        "disabled quirks do not rewrite present mode");

  // Restore defaults for any later test.
  set_quirks_for_test(Quirks{});
}

void test_hooks() {
  const auto physical = reinterpret_cast<VkPhysicalDevice>(static_cast<uintptr_t>(0x1234));

  Quirks q;
  q.enabled = true;
  q.clamp_limits = true;
  q.memory_budget = true;
  q.mask_bda = true;
  q.present_mode_set = false;
  set_quirks_for_test(q);

  InstanceCtx ctx;

  // vkGetPhysicalDeviceProperties: lower-only clamp.
  ctx.down.GetPhysicalDeviceProperties = [](VkPhysicalDevice, VkPhysicalDeviceProperties* props) {
    props->limits.maxPerStageDescriptorSampledImages = 0xffffffffu;
    props->limits.maxDescriptorSetSampledImages = 0xffffffffu;
  };
  VkPhysicalDeviceProperties props{};
  hook_get_physical_device_properties(&ctx, physical, &props);
  check(props.limits.maxPerStageDescriptorSampledImages == kMaxDescriptorCount,
        "hook clamps properties");

  // vkGetPhysicalDeviceProperties2 + maintenance3 in the pNext chain.
  ctx.down.GetPhysicalDeviceProperties2 = [](VkPhysicalDevice, VkPhysicalDeviceProperties2* out) {
    out->properties.limits.maxPerStageDescriptorSampledImages = 0xffffffffu;
    auto* maintenance = reinterpret_cast<VkPhysicalDeviceMaintenance3Properties*>(out->pNext);
    maintenance->maxMemoryAllocationSize = 8ull * 1024 * 1024 * 1024;
  };
  VkPhysicalDeviceMaintenance3Properties maintenance{};
  maintenance.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_3_PROPERTIES;
  VkPhysicalDeviceProperties2 props2{};
  props2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
  props2.pNext = &maintenance;
  hook_get_physical_device_properties2(&ctx, physical, &props2);
  check(props2.properties.limits.maxPerStageDescriptorSampledImages == kMaxDescriptorCount,
        "hook clamps properties2");
  check(maintenance.maxMemoryAllocationSize == kMaxMemoryAllocationSize,
        "hook clamps maintenance3");

  // vkGetPhysicalDeviceFeatures2: BDA mask.
  ctx.down.GetPhysicalDeviceFeatures2 = [](VkPhysicalDevice, VkPhysicalDeviceFeatures2* out) {
    auto* bda = reinterpret_cast<VkPhysicalDeviceVulkan12Features*>(out->pNext);
    bda->bufferDeviceAddress = VK_TRUE;
  };
  VkPhysicalDeviceVulkan12Features vulkan12{};
  vulkan12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
  VkPhysicalDeviceFeatures2 features{};
  features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
  features.pNext = &vulkan12;
  hook_get_physical_device_features2(&ctx, physical, &features);
  check(vulkan12.bufferDeviceAddress == VK_FALSE, "hook masks bufferDeviceAddress");

  // vkGetPhysicalDeviceMemoryProperties2: synthetic budget.
  ctx.down.GetPhysicalDeviceMemoryProperties2 =
      [](VkPhysicalDevice, VkPhysicalDeviceMemoryProperties2* out) {
        out->memoryProperties.memoryHeapCount = 2;
        out->memoryProperties.memoryHeaps[0].size = 1000;
        out->memoryProperties.memoryHeaps[1].size = 2000;
      };
  VkPhysicalDeviceMemoryBudgetPropertiesEXT budget{};
  budget.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT;
  VkPhysicalDeviceMemoryProperties2 memory{};
  memory.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2;
  memory.pNext = &budget;
  hook_get_physical_device_memory_properties2(&ctx, physical, &memory);
  check(budget.heapBudget[0] == 1000, "hook fills heap budget 0");
  check(budget.heapBudget[1] == 2000, "hook fills heap budget 1");
  check(budget.heapBudget[2] == 0, "hook clears unused heap budget");

  // vkEnumerateDeviceExtensionProperties: append the synthetic extension and
  // honour the two-call protocol.
  ctx.down.EnumerateDeviceExtensionProperties =
      [](VkPhysicalDevice, const char*, uint32_t* count, VkExtensionProperties* out) {
        static const char* names[] = {"VK_KHR_swapchain", "VK_KHR_synchronization2"};
        if (!out) {
          *count = 2;
          return VK_SUCCESS;
        }
        const uint32_t n = *count < 2 ? *count : 2;
        for (uint32_t i = 0; i < n; ++i) {
          std::memset(&out[i], 0, sizeof(out[i]));
          std::strncpy(out[i].extensionName, names[i], sizeof(out[i].extensionName) - 1);
          out[i].specVersion = 1;
        }
        *count = n;
        return n < 2 ? VK_INCOMPLETE : VK_SUCCESS;
      };

  uint32_t count = 0;
  check(hook_enumerate_device_extension_properties(&ctx, physical, nullptr, &count, nullptr) ==
            VK_SUCCESS,
        "extension count query");
  check(count == 3, "extension count includes synthetic entry");

  VkExtensionProperties list[8]{};
  count = 8;
  check(hook_enumerate_device_extension_properties(&ctx, physical, nullptr, &count, list) ==
            VK_SUCCESS,
        "extension list query");
  check(count == 3, "extension list size");
  check(std::strcmp(list[2].extensionName, "VK_EXT_memory_budget") == 0,
        "extension list appends memory_budget");

  // Driver-only enumeration (another layer) is untouched.
  count = 8;
  hook_enumerate_device_extension_properties(&ctx, physical, "VK_LAYER_test", &count, list);
  check(count == 2, "other layer enumeration untouched");

  // The loader queries our own layer by name and must see only what the layer
  // contributes, not the driver's list.
  count = 8;
  check(hook_enumerate_device_extension_properties(&ctx, physical, kLayerName, &count, list) ==
            VK_SUCCESS,
        "own layer extension query succeeds");
  check(count == 1, "own layer reports only synthetic extension");
  check(std::strcmp(list[0].extensionName, "VK_EXT_memory_budget") == 0,
        "own layer synthetic extension name");
  count = 0;
  list[0] = VkExtensionProperties{};
  check(hook_enumerate_device_extension_properties(&ctx, physical, kLayerName, &count, list) ==
            VK_INCOMPLETE,
        "own layer reports incomplete for a short buffer");
  check(count == 0, "own layer short buffer writes nothing");

  // With the quirk disabled the layer contributes no extensions.
  Quirks disabled;
  disabled.enabled = false;
  set_quirks_for_test(disabled);
  count = 8;
  check(hook_enumerate_device_extension_properties(&ctx, physical, kLayerName, &count, list) ==
            VK_SUCCESS,
        "disabled own layer query succeeds");
  check(count == 0, "disabled own layer contributes nothing");
  set_quirks_for_test(q);

  set_quirks_for_test(Quirks{});
}

void test_m2_helpers() {
  VkFormat format = VK_FORMAT_UNDEFINED;
  check(parse_format_name("VK_FORMAT_R8G8B8A8_UNORM", &format), "parse full format name");
  check(format == VK_FORMAT_R8G8B8A8_UNORM, "parsed full format value");
  check(parse_format_name("bgra8_srgb", &format), "parse format alias");
  check(format == VK_FORMAT_B8G8R8A8_SRGB, "parsed alias value");
  check(!parse_format_name("nonsense", &format), "reject unknown format");

  uint8_t comp[4] = {0, 1, 2, 3};
  check(parse_swizzle("bgra", comp), "parse bgra swizzle");
  check(comp[0] == 2 && comp[1] == 1 && comp[2] == 0 && comp[3] == 3, "bgra component mapping");
  check(parse_swizzle("r,g,b,1", comp), "parse comma swizzle");
  check(comp[3] == 4, "constant one component");
  check(!parse_swizzle("rg", comp), "reject short swizzle");

  Quirks q;
  q.enabled = true;
  q.surface_format_set = true;
  q.surface_format = VK_FORMAT_R8G8B8A8_UNORM;
  q.surface_format_hide = true;
  check(keep_surface_format(q, VK_FORMAT_R8G8B8A8_UNORM), "keep requested format");
  check(keep_surface_format(q, VK_FORMAT_R8G8B8A8_SRGB), "keep srgb counterpart");
  check(!keep_surface_format(q, VK_FORMAT_B8G8R8A8_UNORM), "hide competing bgra");
  q.surface_format_hide = false;
  check(keep_surface_format(q, VK_FORMAT_B8G8R8A8_UNORM), "keep all when hide disabled");

  q.mask_extensions = {"VK_KHR_synchronization2", "VK_EXT_robustness2"};
  check(is_extension_masked(q, "VK_KHR_synchronization2"), "mask listed extension");
  check(!is_extension_masked(q, "VK_KHR_swapchain"), "unlisted extension survives");

  q.mask_features = {"shaderDrawParameters", "shaderClipDistance"};
  check(is_feature_masked(q, "shaderDrawParameters"), "mask listed feature");
  check(is_feature_masked(q, "shaderClipDistance"), "mask second feature");
  check(!is_feature_masked(q, "shaderCullDistance"), "unlisted feature survives");

  Quirks disabled;
  disabled.enabled = false;
  disabled.surface_format_set = true;
  disabled.surface_format = VK_FORMAT_R8G8B8A8_UNORM;
  disabled.mask_features = {"shaderDrawParameters"};
  check(keep_surface_format(disabled, VK_FORMAT_B8G8R8A8_UNORM), "disabled keeps every format");
  check(!is_feature_masked(disabled, "shaderDrawParameters"), "disabled masks no feature");
}

void test_m3_2_helpers() {
  std::vector<uint32_t> frames;
  check(parse_u32_list("300,1200,2400", &frames), "parse dump frame list");
  check(frames.size() == 3 && frames[0] == 300 && frames[1] == 1200 && frames[2] == 2400,
        "dump frame list values");
  check(parse_u32_list(" 1 , 2 ,, 3 ", &frames), "tolerate whitespace and empty items");
  check(frames.size() == 3 && frames[2] == 3, "whitespace list values");
  check(!parse_u32_list("", &frames) && frames.empty(), "reject empty list");
  check(!parse_u32_list("abc", &frames) && frames.empty(), "reject non-numeric list");

  Quirks q;
  q.enabled = true;
  q.dump_frames = {300, 1200};
  check(should_dump_frame(q, 300), "dump first configured frame");
  check(should_dump_frame(q, 1200), "dump second configured frame");
  check(!should_dump_frame(q, 301), "skip unlisted frame");
  q.dump_frames.clear();
  q.dump_frame = 42;
  check(should_dump_frame(q, 42), "legacy single dump frame");
  check(!should_dump_frame(q, 43), "legacy frame does not leak");
  q.enabled = false;
  check(!should_dump_frame(q, 42), "disabled dumps nothing");
}

void test_m3_3_quirks() {
  unsetenv("PVRMINE_DISABLE");
  unsetenv("PVRMINE_FORCE_NO_STENCIL");
  unsetenv("PVRMINE_FORCE_DEPTH_ALWAYS");
  unsetenv("PVRMINE_LOG_DESCRIPTORS");
  unsetenv("PVRMINE_LOG_INDIRECT_ARGS");
  unsetenv("PVRMINE_FORCE_OPAQUE");
  Quirks defaults = pvrmine::detail::load_quirks();
  check(defaults.enabled, "m3.3 default enabled");
  check(!defaults.force_no_stencil, "force no stencil default off");
  check(!defaults.force_depth_always, "force depth always default off");
  check(!defaults.log_descriptors, "descriptor logging default off");
  check(defaults.log_indirect_args, "indirect args logging default on");

  setenv("PVRMINE_FORCE_NO_STENCIL", "1", 1);
  setenv("PVRMINE_FORCE_DEPTH_ALWAYS", "1", 1);
  setenv("PVRMINE_FORCE_OPAQUE", "1", 1);
  setenv("PVRMINE_LOG_DESCRIPTORS", "1", 1);
  setenv("PVRMINE_LOG_INDIRECT_ARGS", "0", 1);
  Quirks tuned = pvrmine::detail::load_quirks();
  check(tuned.force_no_stencil, "force no stencil parsed");
  check(tuned.force_depth_always, "force depth always parsed");
  check(tuned.force_opaque, "force opaque parsed");
  check(tuned.log_descriptors, "descriptor logging parsed");
  check(!tuned.log_indirect_args, "indirect args logging can be disabled");

  setenv("PVRMINE_DISABLE", "1", 1);
  Quirks disabled = pvrmine::detail::load_quirks();
  check(!disabled.enabled, "m3.3 disable parsed");
  check(!disabled.force_no_stencil && !disabled.force_depth_always,
        "disable leaves new knobs inert");

  unsetenv("PVRMINE_DISABLE");
  unsetenv("PVRMINE_FORCE_NO_STENCIL");
  unsetenv("PVRMINE_FORCE_DEPTH_ALWAYS");
  unsetenv("PVRMINE_FORCE_OPAQUE");
  unsetenv("PVRMINE_LOG_DESCRIPTORS");
  unsetenv("PVRMINE_LOG_INDIRECT_ARGS");
}

std::vector<uint32_t> make_fragment_spirv(bool with_fetch, bool msaa_image = false) {
  std::vector<uint32_t> words = {0x07230203, 0x00010000, 0, 20, 0};
  auto ins = [&](uint16_t op, std::initializer_list<uint32_t> operands) {
    words.push_back((static_cast<uint32_t>(operands.size() + 1) << 16) | op);
    for (uint32_t operand : operands) words.push_back(operand);
  };
  ins(17, {1});                                        // OpCapability Shader
  ins(14, {0, 1});                                     // OpMemoryModel Logical GLSL450
  ins(15, {4, 7, 0x6e69616du, 0});                     // OpEntryPoint Fragment %7 "main"
  ins(71, {6, 30, 0});                                 // OpDecorate %6 Location 0
  ins(19, {4});                                        // OpTypeVoid %4
  ins(22, {1, 32});                                    // OpTypeFloat %1 32
  ins(23, {2, 1, 4});                                  // OpTypeVector %2 %1 4
  ins(32, {3, 3, 2});                                  // OpTypePointer %3 Output %2
  ins(59, {3, 6, 3});                                  // OpVariable %3 %6 Output
  // Sampled image (%10 image, %11 sampled image, %13 UniformConstant var) so
  // the module has the minimal present-blitter resource footprint.
  ins(25, {10, 1, 2, 0, 0, msaa_image ? 1u : 0u, 1, 0});  // OpTypeImage(MS flag)
  ins(27, {11, 10});                                   // OpTypeSampledImage
  ins(32, {12, 0, 11});                                // OpTypePointer UniformConstant
  ins(59, {12, 13, 0});                                // OpVariable UniformConstant
  ins(32, {14, 9, 1});                                 // OpTypePointer PushConstant float
  ins(59, {14, 15, 9});                                // OpVariable PushConstant
  ins(33, {5, 4});                                     // OpTypeFunction %5 %4
  ins(54, {4, 7, 0, 5});                               // OpFunction %4 %7 None %5
  ins(248, {8});                                       // OpLabel %8
  if (with_fetch) {
    ins(95, {2, 9, 1, 8});                             // OpImageFetch %2 %9 %1 %8
  } else {
    ins(45, {2, 9});                                   // OpUndef %2 %9
  }
  ins(62, {6, 9});                                     // OpStore %6 %9
  ins(253, {});                                        // OpReturn
  ins(56, {});                                         // OpFunctionEnd
  return words;
}

void test_spirv_swizzle() {
  const uint8_t bgra[4] = {2, 1, 0, 3};
  std::vector<uint32_t> present = make_fragment_spirv(true);
  SpirvSwizzleResult result =
      spirv_swizzle_fragment_output(present.data(), present.size() * sizeof(uint32_t), bgra, true);
  check(result.parsed, "swizzle parses present module");
  check(result.present_like, "swizzle recognizes present signature");
  check(result.changed, "swizzle rewrites output store");
  check(result.code.size() > present.size(), "swizzle inserts helper instructions");
  check(result.code[3] > present[3], "swizzle raises the id bound");

  SpirvInfo info;
  check(spirv_analyze(result.code.data(), result.code.size() * sizeof(uint32_t), info),
        "swizzled module still parses");
  check(info.valid, "swizzled module valid flag");

  // A module without OpImageFetch is not treated as the present shader unless
  // the caller explicitly asks for every fragment output.
  std::vector<uint32_t> plain = make_fragment_spirv(false);
  SpirvSwizzleResult rejected =
      spirv_swizzle_fragment_output(plain.data(), plain.size() * sizeof(uint32_t), bgra, true);
  check(!rejected.changed, "signature check rejects plain fragment shader");
  SpirvSwizzleResult forced =
      spirv_swizzle_fragment_output(plain.data(), plain.size() * sizeof(uint32_t), bgra, false);
  check(forced.changed, "forced swizzle patches plain fragment shader");

  // An MSAA resolve shader (multisampled image) must not look present-like.
  std::vector<uint32_t> resolve = make_fragment_spirv(true, true);
  SpirvSwizzleResult msaa =
      spirv_swizzle_fragment_output(resolve.data(), resolve.size() * sizeof(uint32_t), bgra, true);
  check(!msaa.present_like, "MSAA resolve shader is not present-like");
  check(!msaa.changed, "signature check rejects MSAA resolve shader");

  std::vector<uint32_t> bad = {0, 0, 0, 0, 0};
  SpirvSwizzleResult invalid =
      spirv_swizzle_fragment_output(bad.data(), bad.size() * sizeof(uint32_t), bgra, false);
  check(!invalid.parsed, "swizzle rejects bad magic");
}

void test_spirv() {  std::vector<uint32_t> words = make_spirv();
  SpirvInfo info;
  check(spirv_analyze(words.data(), words.size() * sizeof(uint32_t), info), "spirv_analyze valid");
  check(info.valid, "spirv valid flag");
  check(info.version == 0x00010000, "spirv version");
  check(info.capabilities.size() == 2, "spirv capability count");
  check(info.has(1), "spirv has Shader");
  check(info.has(11), "spirv has Int64");
  check(info.entry_points.size() == 1, "spirv entry point count");
  check(info.entry_points[0].name == "main", "spirv entry point name");
  check(info.entry_points[0].model_name == "Fragment", "spirv entry point model");
  check_equal(spirv_capability_name(11), "Int64", "spirv capability name");

  uint32_t bad[] = {0, 0, 0, 0, 0};
  SpirvInfo bad_info;
  check(!spirv_analyze(bad, sizeof(bad), bad_info), "spirv_analyze rejects bad magic");
  check(!bad_info.valid, "spirv bad invalid flag");

  std::vector<uint32_t> truncated = make_spirv();
  truncated.pop_back();
  SpirvInfo truncated_info;
  check(!spirv_analyze(truncated.data(), truncated.size() * sizeof(uint32_t), truncated_info),
        "spirv_analyze rejects truncated module");
}

}  // namespace

int main() {
  // Keep self-test log files inside the build directory instead of $HOME.
  setenv("PVRMINE_LOG_DIR", ".", 1);
  test_json();
  test_formats();
  test_spirv();
  test_spirv_swizzle();
  test_quirks();
  test_hooks();
  test_m2_helpers();
  test_m3_2_helpers();
  test_m3_3_quirks();
  if (g_failures) {
    std::fprintf(stderr, "%d test(s) failed\n", g_failures);
    return 1;
  }
  std::printf("all pvrmine host tests passed\n");
  return 0;
}
