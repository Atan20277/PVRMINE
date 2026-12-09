#include "core/hooks.h"

#include "common/json.h"
#include "common/log.h"
#include "core/baseline.h"
#include "core/format.h"
#include "core/spirv.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_set>
#include <vector>

namespace pvrmine {
namespace {

std::mutex g_shader_mutex;
std::unordered_set<uint64_t> g_seen_shaders;

uint64_t fnv1a(const void* data, size_t size) {
  const unsigned char* p = static_cast<const unsigned char*>(data);
  uint64_t h = 1469598103934665603ull;
  for (size_t i = 0; i < size; ++i) {
    h ^= p[i];
    h *= 1099511628211ull;
  }
  return h;
}

std::string hex64(uint64_t v) {
  char buf[24];
  std::snprintf(buf, sizeof(buf), "0x%016llx", static_cast<unsigned long long>(v));
  return buf;
}

std::string stage_flags_array(uint64_t flags) {
  std::vector<std::string> out;
  if (flags & VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT) out.push_back("\"TOP_OF_PIPE\"");
  if (flags & VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT) out.push_back("\"DRAW_INDIRECT\"");
  if (flags & VK_PIPELINE_STAGE_VERTEX_INPUT_BIT) out.push_back("\"VERTEX_INPUT\"");
  if (flags & VK_PIPELINE_STAGE_VERTEX_SHADER_BIT) out.push_back("\"VERTEX_SHADER\"");
  if (flags & VK_PIPELINE_STAGE_TESSELLATION_CONTROL_SHADER_BIT) out.push_back("\"TESSELLATION_CONTROL\"");
  if (flags & VK_PIPELINE_STAGE_TESSELLATION_EVALUATION_SHADER_BIT) out.push_back("\"TESSELLATION_EVALUATION\"");
  if (flags & VK_PIPELINE_STAGE_GEOMETRY_SHADER_BIT) out.push_back("\"GEOMETRY_SHADER\"");
  if (flags & VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT) out.push_back("\"FRAGMENT_SHADER\"");
  if (flags & VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT) out.push_back("\"EARLY_FRAGMENT_TESTS\"");
  if (flags & VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT) out.push_back("\"LATE_FRAGMENT_TESTS\"");
  if (flags & VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT) out.push_back("\"COLOR_ATTACHMENT_OUTPUT\"");
  if (flags & VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT) out.push_back("\"COMPUTE_SHADER\"");
  if (flags & VK_PIPELINE_STAGE_TRANSFER_BIT) out.push_back("\"TRANSFER\"");
  if (flags & VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT) out.push_back("\"BOTTOM_OF_PIPE\"");
  if (flags & VK_PIPELINE_STAGE_HOST_BIT) out.push_back("\"HOST\"");
  if (flags & VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT) out.push_back("\"ALL_GRAPHICS\"");
  if (flags & VK_PIPELINE_STAGE_ALL_COMMANDS_BIT) out.push_back("\"ALL_COMMANDS\"");
  return json_array(out.data(), out.size());
}

std::string access_flags_array(uint64_t flags) {
  std::vector<std::string> out;
  if (flags & VK_ACCESS_INDIRECT_COMMAND_READ_BIT) out.push_back("\"INDIRECT_READ\"");
  if (flags & VK_ACCESS_INDEX_READ_BIT) out.push_back("\"INDEX_READ\"");
  if (flags & VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT) out.push_back("\"VERTEX_ATTRIBUTE_READ\"");
  if (flags & VK_ACCESS_UNIFORM_READ_BIT) out.push_back("\"UNIFORM_READ\"");
  if (flags & VK_ACCESS_INPUT_ATTACHMENT_READ_BIT) out.push_back("\"INPUT_ATTACHMENT_READ\"");
  if (flags & VK_ACCESS_SHADER_READ_BIT) out.push_back("\"SHADER_READ\"");
  if (flags & VK_ACCESS_SHADER_WRITE_BIT) out.push_back("\"SHADER_WRITE\"");
  if (flags & VK_ACCESS_COLOR_ATTACHMENT_READ_BIT) out.push_back("\"COLOR_ATTACHMENT_READ\"");
  if (flags & VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT) out.push_back("\"COLOR_ATTACHMENT_WRITE\"");
  if (flags & VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT) out.push_back("\"DEPTH_STENCIL_READ\"");
  if (flags & VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT) out.push_back("\"DEPTH_STENCIL_WRITE\"");
  if (flags & VK_ACCESS_TRANSFER_READ_BIT) out.push_back("\"TRANSFER_READ\"");
  if (flags & VK_ACCESS_TRANSFER_WRITE_BIT) out.push_back("\"TRANSFER_WRITE\"");
  if (flags & VK_ACCESS_HOST_READ_BIT) out.push_back("\"HOST_READ\"");
  if (flags & VK_ACCESS_HOST_WRITE_BIT) out.push_back("\"HOST_WRITE\"");
  if (flags & VK_ACCESS_MEMORY_READ_BIT) out.push_back("\"MEMORY_READ\"");
  if (flags & VK_ACCESS_MEMORY_WRITE_BIT) out.push_back("\"MEMORY_WRITE\"");
  return json_array(out.data(), out.size());
}

std::string extent_array(const VkExtent3D& extent) {
  return json_array(json_u32(extent.width), json_array(json_u32(extent.height), json_u32(extent.depth)));
}

bool json_bool_env(const char* name, bool fallback) {
  return env_flag(name, fallback);
}

VkResult query_image_support(DeviceCtx* dev, const VkImageCreateInfo* ci,
                             VkImageFormatProperties* out) {
  if (!dev || !dev->inst) return VK_ERROR_INITIALIZATION_FAILED;
  const InstanceDispatch& down = dev->inst->down;
  if (down.GetPhysicalDeviceImageFormatProperties2) {
    VkPhysicalDeviceImageFormatInfo2 info{};
    info.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2;
    info.format = ci->format;
    info.type = ci->imageType;
    info.tiling = ci->tiling;
    info.usage = ci->usage;
    info.flags = ci->flags;

    VkImageFormatProperties2 props{};
    props.sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2;
    const VkResult result =
        down.GetPhysicalDeviceImageFormatProperties2(dev->physical, &info, &props);
    if (out) *out = props.imageFormatProperties;
    return result;
  }
  if (down.GetPhysicalDeviceImageFormatProperties) {
    return down.GetPhysicalDeviceImageFormatProperties(dev->physical, ci->format, ci->imageType,
                                                       ci->tiling, ci->usage, ci->flags, out);
  }
  return VK_ERROR_EXTENSION_NOT_PRESENT;
}

std::string result_name(VkResult result) {
  switch (result) {
    case VK_SUCCESS: return "SUCCESS";
    case VK_ERROR_FORMAT_NOT_SUPPORTED: return "FORMAT_NOT_SUPPORTED";
    case VK_ERROR_EXTENSION_NOT_PRESENT: return "EXTENSION_NOT_PRESENT";
    case VK_ERROR_INITIALIZATION_FAILED: return "INITIALIZATION_FAILED";
    default: return "VkResult#" + std::to_string(static_cast<int>(result));
  }
}

std::string shader_issues(const SpirvInfo& info, const DeviceCtx* dev) {
  std::vector<std::string> issues;
  if (!dev || !dev->features_valid) return json_array(issues.data(), issues.size());
  const VkPhysicalDeviceFeatures& f = dev->features;

  auto need = [&](uint32_t capability, bool supported, const char* feature) {
    if (info.has(capability) && !supported) {
      issues.push_back(json_string(std::string(spirv_capability_name(capability)) +
                                   " but device feature " + feature + " is false"));
    }
  };

  need(2, f.geometryShader, "geometryShader");
  need(3, f.tessellationShader, "tessellationShader");
  need(10, f.shaderFloat64, "shaderFloat64");
  need(11, f.shaderInt64, "shaderInt64");
  need(22, f.shaderInt16, "shaderInt16");
  need(25, f.shaderImageGatherExtended, "shaderImageGatherExtended");
  need(27, f.shaderStorageImageMultisample, "shaderStorageImageMultisample");
  need(41, f.shaderResourceResidency, "shaderResourceResidency");
  need(42, f.shaderResourceMinLod, "shaderResourceMinLod");
  need(49, f.shaderStorageImageExtendedFormats, "shaderStorageImageExtendedFormats");
  need(55, f.shaderStorageImageReadWithoutFormat, "shaderStorageImageReadWithoutFormat");
  need(56, f.shaderStorageImageWriteWithoutFormat, "shaderStorageImageWriteWithoutFormat");
  need(57, f.multiViewport, "multiViewport");

  if (info.has(39)) {
    issues.push_back(json_string("Int8 capability requires VK_KHR_shader_8bit_storage/VK_KHR_shader_float16_int8"));
  }
  if (info.has(61)) {
    issues.push_back(json_string("subgroup (GroupNonUniform) capability; verify PhysicalDeviceSubgroupProperties"));
  }
  return json_array(issues.data(), issues.size());
}

std::string capabilities_json(const SpirvInfo& info) {
  std::vector<std::string> out;
  out.reserve(info.capabilities.size());
  for (uint32_t c : info.capabilities) {
    out.push_back(json_string(spirv_capability_name(c)));
  }
  return json_array(out.data(), out.size());
}

std::string extensions_json(const SpirvInfo& info) {
  std::vector<std::string> out;
  out.reserve(info.extensions.size());
  for (const auto& e : info.extensions) out.push_back(json_string(e));
  return json_array(out.data(), out.size());
}

std::string entry_points_json(const SpirvInfo& info) {
  std::vector<std::string> out;
  out.reserve(info.entry_points.size());
  for (const auto& ep : info.entry_points) {
    out.push_back("{\"name\":" + json_string(ep.name) + ",\"model\":" + json_string(ep.model_name) + "}");
  }
  return json_array(out.data(), out.size());
}

}  // namespace

void on_instance_created(InstanceCtx* inst) {
  if (!inst) return;
  log_line('I', "instance created proxy=%d icd=%d version=%s", inst->proxy ? 1 : 0,
           inst->icd ? 1 : 0, PVRMINE_VERSION);
}

void on_device_created(DeviceCtx* dev) {
  if (!dev) return;
  log_init(dev->proxy ? "proxy" : "layer");
  capture_baseline(dev);
}

VkResult hook_create_image(DeviceCtx* dev, const VkImageCreateInfo* ci,
                           const VkAllocationCallbacks* allocator, VkImage* image) {
  if (!dev || !ci || !dev->down.CreateImage) return VK_ERROR_INITIALIZATION_FAILED;
  const VkResult result = dev->down.CreateImage(dev->device, ci, allocator, image);
  dev->images.fetch_add(1, std::memory_order_relaxed);

  if (!log_enabled() || !json_bool_env("PVRMINE_LOG_IMAGES", true)) return result;

  VkImageFormatProperties props{};
  const VkResult support = query_image_support(dev, ci, &props);

  std::string fields;
  fields += "\"format\":" + json_string(format_name(ci->format));
  fields += ",\"imageType\":" + json_string(image_type_name(ci->imageType));
  fields += ",\"extent\":" + extent_array(ci->extent);
  fields += ",\"mipLevels\":" + json_u32(ci->mipLevels);
  fields += ",\"arrayLayers\":" + json_u32(ci->arrayLayers);
  fields += ",\"samples\":" + json_string(sample_count_name(ci->samples));
  fields += ",\"tiling\":" + json_string(tiling_name(ci->tiling));
  fields += ",\"usage\":" + image_usage_array(ci->usage);
  fields += ",\"flags\":" + image_create_flags_array(ci->flags);
  fields += ",\"sharingMode\":" + json_string(sharing_mode_name(ci->sharingMode));
  fields += ",\"initialLayout\":" + json_u32(static_cast<uint32_t>(ci->initialLayout));
  fields += ",\"result\":" + json_string(result_name(result));
  fields += ",\"supportQuery\":" + json_string(result_name(support));
  fields += ",\"supported\":" + json_bool(support == VK_SUCCESS);
  if (support == VK_SUCCESS) {
    fields += ",\"sampleCounts\":" + json_u32(props.sampleCounts);
    fields += ",\"maxExtent\":" + extent_array(props.maxExtent);
    fields += ",\"maxResourceSize\":" + json_u64(props.maxResourceSize);
  }

  log_event("image", support == VK_SUCCESS ? "create" : "unsupported-query", fields);
  if (support != VK_SUCCESS) {
    log_line('W', "IMAGE unsupported query format=%s usage=0x%x type=%s tiling=%s query=%s result=%s",
             format_name(ci->format).c_str(), ci->usage, image_type_name(ci->imageType).c_str(),
             tiling_name(ci->tiling).c_str(), result_name(support).c_str(), result_name(result).c_str());
  }
  return result;
}

void hook_destroy_image(DeviceCtx* dev, VkImage image, const VkAllocationCallbacks* allocator) {
  if (dev && dev->down.DestroyImage) dev->down.DestroyImage(dev->device, image, allocator);
}

VkResult hook_create_shader_module(DeviceCtx* dev, const VkShaderModuleCreateInfo* ci,
                                   const VkAllocationCallbacks* allocator, VkShaderModule* module) {
  if (!dev || !ci || !dev->down.CreateShaderModule) return VK_ERROR_INITIALIZATION_FAILED;
  const VkResult result = dev->down.CreateShaderModule(dev->device, ci, allocator, module);
  dev->shaders.fetch_add(1, std::memory_order_relaxed);

  if (!log_enabled() || !json_bool_env("PVRMINE_LOG_SHADERS", true)) return result;
  if (!ci->pCode || ci->codeSize < 5 * sizeof(uint32_t)) return result;

  SpirvInfo info;
  const bool parsed = spirv_analyze(ci->pCode, ci->codeSize, info);
  const uint64_t hash = fnv1a(ci->pCode, ci->codeSize);

  bool first = false;
  {
    std::lock_guard<std::mutex> lock(g_shader_mutex);
    first = g_seen_shaders.insert(hash).second;
  }
  if (!first) return result;

  std::string spv_path;
  const std::string dir = log_dir();
  if (parsed && !dir.empty()) {
    const std::string spv_dir = dir + "/spv";
    ensure_dir(spv_dir);
    spv_path = spv_dir + "/" + hex64(hash) + ".spv";
    if (!write_file(spv_path, ci->pCode, ci->codeSize)) spv_path = "(write failed)";
  }

  std::string fields;
  fields += "\"hash\":" + json_string(hex64(hash));
  fields += ",\"codeSize\":" + json_u64(ci->codeSize);
  fields += ",\"result\":" + json_string(result_name(result));
  fields += ",\"parsed\":" + json_bool(parsed);
  if (parsed) {
    fields += ",\"spirvVersion\":" + json_string(spirv_version_string(info.version));
    fields += ",\"generator\":\"0x" + hex64(info.generator).substr(2) + "\"";
    fields += ",\"bound\":" + json_u32(info.bound);
    fields += ",\"capabilities\":" + capabilities_json(info);
    fields += ",\"extensions\":" + extensions_json(info);
    fields += ",\"entryPoints\":" + entry_points_json(info);
    fields += ",\"issues\":" + shader_issues(info, dev);
  } else {
    fields += ",\"parseError\":" + json_string(info.parse_error);
  }
  fields += ",\"spv\":" + json_string(spv_path);

  log_event("shader", "create", fields);

  if (!parsed) {
    log_line('W', "SHADER unparsed hash=%s error=%s", hex64(hash).c_str(), info.parse_error.c_str());
  } else {
    log_line('I', "SHADER hash=%s ver=%s caps=%zu entries=%zu spv=%s", hex64(hash).c_str(),
             spirv_version_string(info.version).c_str(), info.capabilities.size(),
             info.entry_points.size(), spv_path.c_str());
    for (const auto& ep : info.entry_points) {
      log_line('I', "SHADER entry name=%s model=%s", ep.name.c_str(), ep.model_name.c_str());
    }
  }
  return result;
}

void hook_destroy_shader_module(DeviceCtx* dev, VkShaderModule module,
                                const VkAllocationCallbacks* allocator) {
  if (dev && dev->down.DestroyShaderModule) {
    dev->down.DestroyShaderModule(dev->device, module, allocator);
  }
}

void hook_cmd_pipeline_barrier(DeviceCtx* dev, VkCommandBuffer cmd, VkPipelineStageFlags src_stage,
                               VkPipelineStageFlags dst_stage, VkDependencyFlags dependency_flags,
                               uint32_t memory_barrier_count, const VkMemoryBarrier* memory_barriers,
                               uint32_t buffer_barrier_count,
                               const VkBufferMemoryBarrier* buffer_barriers,
                               uint32_t image_barrier_count,
                               const VkImageMemoryBarrier* image_barriers) {
  if (!dev || !dev->down.CmdPipelineBarrier) return;
  const uint64_t index = dev->barriers.fetch_add(1, std::memory_order_relaxed) + 1;

  if (log_enabled() && json_bool_env("PVRMINE_LOG_BARRIERS", true)) {
    const bool verbose = index <= 200 || (index % 500) == 0;
    if (verbose) {
      std::string fields;
      fields += "\"index\":" + json_u64(index);
      fields += ",\"api\":\"vkCmdPipelineBarrier\"";
      fields += ",\"srcStage\":" + stage_flags_array(src_stage);
      fields += ",\"dstStage\":" + stage_flags_array(dst_stage);
      fields += ",\"dependencyFlags\":" + json_u32(dependency_flags);
      fields += ",\"memoryBarriers\":" + json_u32(memory_barrier_count);
      fields += ",\"bufferBarriers\":" + json_u32(buffer_barrier_count);
      fields += ",\"imageBarriers\":" + json_u32(image_barrier_count);

      std::vector<std::string> images;
      const uint32_t limit = image_barrier_count < 16 ? image_barrier_count : 16;
      for (uint32_t i = 0; i < limit; ++i) {
        const VkImageMemoryBarrier& b = image_barriers[i];
        std::string e = "{";
        e += "\"oldLayout\":" + json_u32(static_cast<uint32_t>(b.oldLayout));
        e += ",\"newLayout\":" + json_u32(static_cast<uint32_t>(b.newLayout));
        e += ",\"srcAccess\":" + access_flags_array(b.srcAccessMask);
        e += ",\"dstAccess\":" + access_flags_array(b.dstAccessMask);
        e += ",\"srcQueueFamily\":" + json_u32(b.srcQueueFamilyIndex);
        e += ",\"dstQueueFamily\":" + json_u32(b.dstQueueFamilyIndex);
        e += ",\"subresourceRange\":{";
        e += "\"aspect\":" + json_u32(b.subresourceRange.aspectMask);
        e += ",\"baseMip\":" + json_u32(b.subresourceRange.baseMipLevel);
        e += ",\"levelCount\":" + json_u32(b.subresourceRange.levelCount);
        e += ",\"baseLayer\":" + json_u32(b.subresourceRange.baseArrayLayer);
        e += ",\"layerCount\":" + json_u32(b.subresourceRange.layerCount);
        e += "}}";
        images.push_back(e);
      }
      fields += ",\"images\":" + json_array(images.data(), images.size());
      log_event("barrier", "record", fields);
    }
  }

  dev->down.CmdPipelineBarrier(cmd, src_stage, dst_stage, dependency_flags,
                               memory_barrier_count, memory_barriers, buffer_barrier_count,
                               buffer_barriers, image_barrier_count, image_barriers);
}

void hook_cmd_pipeline_barrier2(DeviceCtx* dev, VkCommandBuffer cmd,
                                const VkDependencyInfo* dependency_info) {
  if (!dev || !dev->down.CmdPipelineBarrier2) return;
  const uint64_t index = dev->barriers.fetch_add(1, std::memory_order_relaxed) + 1;

  if (log_enabled() && dependency_info && json_bool_env("PVRMINE_LOG_BARRIERS", true)) {
    const bool verbose = index <= 200 || (index % 500) == 0;
    if (verbose) {
      std::string fields;
      fields += "\"index\":" + json_u64(index);
      fields += ",\"api\":\"vkCmdPipelineBarrier2\"";
      fields += ",\"dependencyFlags\":" + json_u32(dependency_info->dependencyFlags);
      fields += ",\"memoryBarriers\":" + json_u32(dependency_info->memoryBarrierCount);
      fields += ",\"bufferBarriers\":" + json_u32(dependency_info->bufferMemoryBarrierCount);
      fields += ",\"imageBarriers\":" + json_u32(dependency_info->imageMemoryBarrierCount);

      std::vector<std::string> images;
      const uint32_t limit =
          dependency_info->imageMemoryBarrierCount < 16 ? dependency_info->imageMemoryBarrierCount : 16;
      for (uint32_t i = 0; i < limit; ++i) {
        const VkImageMemoryBarrier2& b = dependency_info->pImageMemoryBarriers[i];
        std::string e = "{";
        e += "\"srcStage\":" + stage_flags_array(b.srcStageMask);
        e += ",\"dstStage\":" + stage_flags_array(b.dstStageMask);
        e += ",\"srcAccess\":" + access_flags_array(b.srcAccessMask);
        e += ",\"dstAccess\":" + access_flags_array(b.dstAccessMask);
        e += ",\"oldLayout\":" + json_u32(static_cast<uint32_t>(b.oldLayout));
        e += ",\"newLayout\":" + json_u32(static_cast<uint32_t>(b.newLayout));
        e += ",\"subresourceRange\":{";
        e += "\"aspect\":" + json_u32(b.subresourceRange.aspectMask);
        e += ",\"baseMip\":" + json_u32(b.subresourceRange.baseMipLevel);
        e += ",\"levelCount\":" + json_u32(b.subresourceRange.levelCount);
        e += ",\"baseLayer\":" + json_u32(b.subresourceRange.baseArrayLayer);
        e += ",\"layerCount\":" + json_u32(b.subresourceRange.layerCount);
        e += "}}";
        images.push_back(e);
      }
      fields += ",\"images\":" + json_array(images.data(), images.size());
      log_event("barrier", "record", fields);
    }
  }

  dev->down.CmdPipelineBarrier2(cmd, dependency_info);
}

VkResult hook_queue_submit(DeviceCtx* dev, VkQueue queue, uint32_t submit_count,
                           const VkSubmitInfo* submits, VkFence fence) {
  if (!dev || !dev->down.QueueSubmit) return VK_ERROR_INITIALIZATION_FAILED;
  const uint64_t index = dev->submits.fetch_add(1, std::memory_order_relaxed) + 1;

  if (log_enabled()) {
    std::string fields;
    fields += "\"index\":" + json_u64(index);
    fields += ",\"phase\":\"begin\"";
    fields += ",\"submitCount\":" + json_u32(submit_count);
    uint32_t cmd_buffers = 0;
    uint32_t waits = 0;
    uint32_t signals = 0;
    for (uint32_t i = 0; i < submit_count; ++i) {
      cmd_buffers += submits[i].commandBufferCount;
      waits += submits[i].waitSemaphoreCount;
      signals += submits[i].signalSemaphoreCount;
    }
    fields += ",\"commandBuffers\":" + json_u32(cmd_buffers);
    fields += ",\"waitSemaphores\":" + json_u32(waits);
    fields += ",\"signalSemaphores\":" + json_u32(signals);
    log_event("submit", "queue", fields);
    log_flush();
  }

  const VkResult result = dev->down.QueueSubmit(queue, submit_count, submits, fence);

  if (log_enabled()) {
    std::string fields;
    fields += "\"index\":" + json_u64(index);
    fields += ",\"phase\":\"end\"";
    fields += ",\"result\":" + json_string(result_name(result));
    log_event("submit", "queue", fields);
    log_flush();
  }
  return result;
}

VkResult hook_queue_submit2(DeviceCtx* dev, VkQueue queue, uint32_t submit_count,
                            const VkSubmitInfo2* submits, VkFence fence) {
  if (!dev || !dev->down.QueueSubmit2) return VK_ERROR_INITIALIZATION_FAILED;
  const uint64_t index = dev->submits.fetch_add(1, std::memory_order_relaxed) + 1;

  if (log_enabled()) {
    uint32_t cmd_buffers = 0;
    uint32_t waits = 0;
    uint32_t signals = 0;
    for (uint32_t i = 0; i < submit_count; ++i) {
      cmd_buffers += submits[i].commandBufferInfoCount;
      waits += submits[i].waitSemaphoreInfoCount;
      signals += submits[i].signalSemaphoreInfoCount;
    }
    std::string fields;
    fields += "\"index\":" + json_u64(index);
    fields += ",\"phase\":\"begin\"";
    fields += ",\"api\":\"vkQueueSubmit2\"";
    fields += ",\"submitCount\":" + json_u32(submit_count);
    fields += ",\"commandBuffers\":" + json_u32(cmd_buffers);
    fields += ",\"waitSemaphores\":" + json_u32(waits);
    fields += ",\"signalSemaphores\":" + json_u32(signals);
    log_event("submit", "queue", fields);
    log_flush();
  }

  const VkResult result = dev->down.QueueSubmit2(queue, submit_count, submits, fence);

  if (log_enabled()) {
    std::string fields;
    fields += "\"index\":" + json_u64(index);
    fields += ",\"phase\":\"end\"";
    fields += ",\"api\":\"vkQueueSubmit2\"";
    fields += ",\"result\":" + json_string(result_name(result));
    log_event("submit", "queue", fields);
    log_flush();
  }
  return result;
}

VkResult hook_queue_present(DeviceCtx* dev, VkQueue queue, const VkPresentInfoKHR* present_info) {
  if (!dev || !dev->down.QueuePresentKHR) return VK_ERROR_INITIALIZATION_FAILED;
  const uint64_t index = dev->presents.fetch_add(1, std::memory_order_relaxed) + 1;
  const VkResult result = dev->down.QueuePresentKHR(queue, present_info);

  if (log_enabled()) {
    std::string fields;
    fields += "\"index\":" + json_u64(index);
    fields += ",\"swapchains\":" + json_u32(present_info ? present_info->swapchainCount : 0);
    fields += ",\"result\":" + json_string(result_name(result));
    log_event("present", "frame", fields);
  }
  return result;
}

VkResult hook_create_swapchain(DeviceCtx* dev, const VkSwapchainCreateInfoKHR* ci,
                               const VkAllocationCallbacks* allocator, VkSwapchainKHR* swapchain) {
  if (!dev || !ci || !dev->down.CreateSwapchainKHR) return VK_ERROR_INITIALIZATION_FAILED;
  const VkResult result = dev->down.CreateSwapchainKHR(dev->device, ci, allocator, swapchain);

  if (log_enabled()) {
    std::string fields;
    fields += "\"format\":" + json_string(format_name(ci->imageFormat));
    fields += ",\"colorSpace\":" + json_string(color_space_name(ci->imageColorSpace));
    fields += ",\"extent\":{\"width\":" + json_u32(ci->imageExtent.width) +
              ",\"height\":" + json_u32(ci->imageExtent.height) + "}";
    fields += ",\"imageArrayLayers\":" + json_u32(ci->imageArrayLayers);
    fields += ",\"imageUsage\":" + image_usage_array(ci->imageUsage);
    fields += ",\"imageSharingMode\":" + json_string(sharing_mode_name(ci->imageSharingMode));
    fields += ",\"preTransform\":" + json_u32(ci->preTransform);
    fields += ",\"compositeAlpha\":" + json_u32(ci->compositeAlpha);
    fields += ",\"presentMode\":" + json_string(present_mode_name(ci->presentMode));
    fields += ",\"clipped\":" + json_bool(ci->clipped);
    fields += ",\"result\":" + json_string(result_name(result));
    log_event("swapchain", "create", fields);
    log_line('I', "SWAPCHAIN format=%s colorSpace=%s presentMode=%s %ux%u result=%s",
             format_name(ci->imageFormat).c_str(), color_space_name(ci->imageColorSpace).c_str(),
             present_mode_name(ci->presentMode).c_str(), ci->imageExtent.width,
             ci->imageExtent.height, result_name(result).c_str());
  }
  return result;
}

VkResult hook_allocate_memory(DeviceCtx* dev, const VkMemoryAllocateInfo* ci,
                              const VkAllocationCallbacks* allocator, VkDeviceMemory* memory) {
  if (!dev || !ci || !dev->down.AllocateMemory) return VK_ERROR_INITIALIZATION_FAILED;
  const VkResult result = dev->down.AllocateMemory(dev->device, ci, allocator, memory);
  dev->allocations.fetch_add(1, std::memory_order_relaxed);

  if (log_enabled()) {
    std::string fields;
    fields += "\"size\":" + json_u64(ci->allocationSize);
    fields += ",\"memoryTypeIndex\":" + json_u32(ci->memoryTypeIndex);
    fields += ",\"result\":" + json_string(result_name(result));
    log_event("memory", "allocate", fields);
  }
  return result;
}

void hook_free_memory(DeviceCtx* dev, VkDeviceMemory memory, const VkAllocationCallbacks* allocator) {
  if (dev && dev->down.FreeMemory) dev->down.FreeMemory(dev->device, memory, allocator);
}

}  // namespace pvrmine
