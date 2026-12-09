#include "core/baseline.h"

#include "common/json.h"
#include "common/log.h"
#include "core/format.h"

#include <cstdint>
#include <cstdio>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace pvrmine {
namespace {

std::mutex g_baseline_mutex;
std::set<uint64_t> g_done;

std::string version_string(uint32_t v) {
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%u.%u.%u (%u.%u.%u)",
                VK_VERSION_MAJOR(v), VK_VERSION_MINOR(v), VK_VERSION_PATCH(v),
                VK_API_VERSION_MAJOR(v), VK_API_VERSION_MINOR(v),
                VK_API_VERSION_PATCH(v));
  return buf;
}

std::string hex_string(uint32_t v) {
  char buf[16];
  std::snprintf(buf, sizeof(buf), "0x%08x", v);
  return buf;
}

std::string feature_list(VkFormatFeatureFlags f) {
  std::vector<std::string> out;
  if (f & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) out.push_back("\"SAMPLED_IMAGE\"");
  if (f & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) out.push_back("\"STORAGE_IMAGE\"");
  if (f & VK_FORMAT_FEATURE_STORAGE_IMAGE_ATOMIC_BIT) out.push_back("\"STORAGE_IMAGE_ATOMIC\"");
  if (f & VK_FORMAT_FEATURE_UNIFORM_TEXEL_BUFFER_BIT) out.push_back("\"UNIFORM_TEXEL_BUFFER\"");
  if (f & VK_FORMAT_FEATURE_STORAGE_TEXEL_BUFFER_BIT) out.push_back("\"STORAGE_TEXEL_BUFFER\"");
  if (f & VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT) out.push_back("\"VERTEX_BUFFER\"");
  if (f & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT) out.push_back("\"COLOR_ATTACHMENT\"");
  if (f & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT) out.push_back("\"COLOR_ATTACHMENT_BLEND\"");
  if (f & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) out.push_back("\"DEPTH_STENCIL_ATTACHMENT\"");
  if (f & VK_FORMAT_FEATURE_BLIT_SRC_BIT) out.push_back("\"BLIT_SRC\"");
  if (f & VK_FORMAT_FEATURE_BLIT_DST_BIT) out.push_back("\"BLIT_DST\"");
  if (f & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) out.push_back("\"FILTER_LINEAR\"");
  if (f & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_MINMAX_BIT) out.push_back("\"FILTER_MINMAX\"");
  if (f & VK_FORMAT_FEATURE_SAMPLED_IMAGE_YCBCR_CONVERSION_LINEAR_FILTER_BIT) out.push_back("\"YCBCR_LINEAR_FILTER\"");
  if (f & VK_FORMAT_FEATURE_SAMPLED_IMAGE_YCBCR_CONVERSION_SEPARATE_RECONSTRUCTION_FILTER_BIT) out.push_back("\"YCBCR_SEPARATE_RECONSTRUCTION\"");
  if (f & VK_FORMAT_FEATURE_SAMPLED_IMAGE_YCBCR_CONVERSION_CHROMA_RECONSTRUCTION_EXPLICIT_BIT) out.push_back("\"YCBCR_EXPLICIT\"");
  if (f & VK_FORMAT_FEATURE_SAMPLED_IMAGE_YCBCR_CONVERSION_CHROMA_RECONSTRUCTION_EXPLICIT_FORCEABLE_BIT) out.push_back("\"YCBCR_EXPLICIT_FORCEABLE\"");
  if (f & VK_FORMAT_FEATURE_DISJOINT_BIT) out.push_back("\"DISJOINT\"");
  if (f & VK_FORMAT_FEATURE_COSITED_CHROMA_SAMPLES_BIT) out.push_back("\"COSITED_CHROMA\"");
  if (f & VK_FORMAT_FEATURE_TRANSFER_SRC_BIT) out.push_back("\"TRANSFER_SRC\"");
  if (f & VK_FORMAT_FEATURE_TRANSFER_DST_BIT) out.push_back("\"TRANSFER_DST\"");
  return json_array(out.data(), out.size());
}

struct FormatProbe {
  VkFormat format;
  const char* dxvk;
  VkImageUsageFlags usage;
  const char* usage_name;
  VkImageCreateFlags flags;
};

const FormatProbe kProbes[] = {
    {VK_FORMAT_B8G8R8A8_UNORM, "D3D BGRA8 backbuffer", VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, "COLOR_ATTACHMENT", 0},
    {VK_FORMAT_B8G8R8A8_SRGB, "D3D BGRA8 sRGB backbuffer", VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, "COLOR_ATTACHMENT", 0},
    {VK_FORMAT_B8G8R8A8_UNORM, "D3D BGRA8 sampled", VK_IMAGE_USAGE_SAMPLED_BIT, "SAMPLED", 0},
    {VK_FORMAT_B8G8R8A8_SRGB, "D3D BGRA8 sRGB sampled", VK_IMAGE_USAGE_SAMPLED_BIT, "SAMPLED", 0},
    {VK_FORMAT_R8G8B8A8_UNORM, "D3D RGBA8", VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, "COLOR_ATTACHMENT", 0},
    {VK_FORMAT_R8G8B8A8_SRGB, "D3D RGBA8 sRGB", VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, "COLOR_ATTACHMENT", 0},
    {VK_FORMAT_A2B10G10R10_UNORM_PACK32, "D3D R10G10B10A2", VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, "COLOR_ATTACHMENT", 0},
    {VK_FORMAT_B10G11R11_UFLOAT_PACK32, "HDR R11G11B10", VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, "COLOR_ATTACHMENT|SAMPLED", 0},
    {VK_FORMAT_R16G16B16A16_SFLOAT, "D3D RGBA16F", VK_IMAGE_USAGE_SAMPLED_BIT, "SAMPLED", 0},
    {VK_FORMAT_R16G16B16A16_SFLOAT, "D3D RGBA16F storage", VK_IMAGE_USAGE_STORAGE_BIT, "STORAGE", 0},
    {VK_FORMAT_R32G32B32A32_SFLOAT, "D3D RGBA32F storage", VK_IMAGE_USAGE_STORAGE_BIT, "STORAGE", 0},
    {VK_FORMAT_R32_SFLOAT, "D3D R32F storage", VK_IMAGE_USAGE_STORAGE_BIT, "STORAGE", 0},
    {VK_FORMAT_D24_UNORM_S8_UINT, "D3D D24S8", VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, "DEPTH_STENCIL", 0},
    {VK_FORMAT_D32_SFLOAT, "D3D D32F", VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, "DEPTH_STENCIL", 0},
    {VK_FORMAT_D32_SFLOAT_S8_UINT, "D3D D32FS8", VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, "DEPTH_STENCIL", 0},
    {VK_FORMAT_BC1_RGBA_UNORM_BLOCK, "D3D BC1", VK_IMAGE_USAGE_SAMPLED_BIT, "SAMPLED", 0},
    {VK_FORMAT_BC1_RGBA_SRGB_BLOCK, "D3D BC1 sRGB", VK_IMAGE_USAGE_SAMPLED_BIT, "SAMPLED", 0},
    {VK_FORMAT_BC2_UNORM_BLOCK, "D3D BC2", VK_IMAGE_USAGE_SAMPLED_BIT, "SAMPLED", 0},
    {VK_FORMAT_BC3_UNORM_BLOCK, "D3D BC3", VK_IMAGE_USAGE_SAMPLED_BIT, "SAMPLED", 0},
    {VK_FORMAT_BC3_SRGB_BLOCK, "D3D BC3 sRGB", VK_IMAGE_USAGE_SAMPLED_BIT, "SAMPLED", 0},
    {VK_FORMAT_BC7_UNORM_BLOCK, "D3D BC7", VK_IMAGE_USAGE_SAMPLED_BIT, "SAMPLED", 0},
    // Android video overlay / decoder path. The BXM-8-256 log shows 94 of
    // these at 1080p; a green or purple frame usually means the YCbCr
    // conversion is being ignored, not that the format is missing.
    {VK_FORMAT_G8_B8R8_2PLANE_420_UNORM, "NV12 video plane (2-plane 4:2:0)",
     VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
     "SAMPLED|TRANSFER", VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT | VK_IMAGE_CREATE_EXTENDED_USAGE_BIT},
};

bool probe_format(const InstanceDispatch& down, VkPhysicalDevice physical, const FormatProbe& probe,
                  VkImageType type, VkImageTiling tiling, VkImageCreateFlags flags,
                  VkImageFormatProperties* props) {
  if (!down.GetPhysicalDeviceImageFormatProperties) return false;
  return down.GetPhysicalDeviceImageFormatProperties(physical, probe.format, type, tiling,
                                                     probe.usage, flags, props) == VK_SUCCESS;
}

class JsonOut {
 public:
  void raw(const std::string& s) { out_ += s; }

  void key(const char* name) {
    if (!object_first_) out_ += ',';
    object_first_ = false;
    out_ += json_string(name);
    out_ += ':';
  }

  void begin_object() {
    out_ += '{';
    object_first_ = true;
  }

  void end_object() {
    out_ += '}';
    object_first_ = false;
  }

  void begin_array(const char* name) {
    key(name);
    out_ += '[';
    array_first_ = true;
  }

  void end_array() {
    out_ += ']';
    array_first_ = false;
  }

  // Call before each element of an array.
  void next_element() {
    if (!array_first_) out_ += ',';
    array_first_ = false;
  }

  void string_element(const std::string& value) {
    next_element();
    out_ += json_string(value);
  }

  void field(const char* name, const std::string& encoded) {
    key(name);
    out_ += encoded;
  }
  void string(const char* name, const std::string& value) { field(name, json_string(value)); }
  void u64(const char* name, uint64_t value) { field(name, json_u64(value)); }
  void u32(const char* name, uint32_t value) { field(name, json_u32(value)); }
  void i64(const char* name, int64_t value) { field(name, json_i64(value)); }
  void dbl(const char* name, double value) { field(name, json_double(value)); }
  void boolean(const char* name, bool value) { field(name, json_bool(value)); }
  const std::string& str() const { return out_; }

 private:
  std::string out_;
  bool object_first_ = true;
  bool array_first_ = true;
};

void build_feature_object(JsonOut& j, const VkPhysicalDeviceFeatures& f) {
  j.begin_object();
  j.boolean("robustBufferAccess", f.robustBufferAccess);
  j.boolean("fullDrawIndexUint32", f.fullDrawIndexUint32);
  j.boolean("imageCubeArray", f.imageCubeArray);
  j.boolean("independentBlend", f.independentBlend);
  j.boolean("geometryShader", f.geometryShader);
  j.boolean("tessellationShader", f.tessellationShader);
  j.boolean("sampleRateShading", f.sampleRateShading);
  j.boolean("dualSrcBlend", f.dualSrcBlend);
  j.boolean("logicOp", f.logicOp);
  j.boolean("multiDrawIndirect", f.multiDrawIndirect);
  j.boolean("drawIndirectFirstInstance", f.drawIndirectFirstInstance);
  j.boolean("depthClamp", f.depthClamp);
  j.boolean("depthBiasClamp", f.depthBiasClamp);
  j.boolean("fillModeNonSolid", f.fillModeNonSolid);
  j.boolean("wideLines", f.wideLines);
  j.boolean("largePoints", f.largePoints);
  j.boolean("alphaToOne", f.alphaToOne);
  j.boolean("multiViewport", f.multiViewport);
  j.boolean("samplerAnisotropy", f.samplerAnisotropy);
  j.boolean("textureCompressionETC2", f.textureCompressionETC2);
  j.boolean("textureCompressionASTC_LDR", f.textureCompressionASTC_LDR);
  j.boolean("textureCompressionBC", f.textureCompressionBC);
  j.boolean("occlusionQueryPrecise", f.occlusionQueryPrecise);
  j.boolean("pipelineStatisticsQuery", f.pipelineStatisticsQuery);
  j.boolean("vertexPipelineStoresAndAtomics", f.vertexPipelineStoresAndAtomics);
  j.boolean("fragmentStoresAndAtomics", f.fragmentStoresAndAtomics);
  j.boolean("shaderTessellationAndGeometryPointSize", f.shaderTessellationAndGeometryPointSize);
  j.boolean("shaderImageGatherExtended", f.shaderImageGatherExtended);
  j.boolean("shaderStorageImageExtendedFormats", f.shaderStorageImageExtendedFormats);
  j.boolean("shaderStorageImageMultisample", f.shaderStorageImageMultisample);
  j.boolean("shaderStorageImageReadWithoutFormat", f.shaderStorageImageReadWithoutFormat);
  j.boolean("shaderStorageImageWriteWithoutFormat", f.shaderStorageImageWriteWithoutFormat);
  j.boolean("shaderUniformBufferArrayDynamicIndexing", f.shaderUniformBufferArrayDynamicIndexing);
  j.boolean("shaderSampledImageArrayDynamicIndexing", f.shaderSampledImageArrayDynamicIndexing);
  j.boolean("shaderStorageBufferArrayDynamicIndexing", f.shaderStorageBufferArrayDynamicIndexing);
  j.boolean("shaderStorageImageArrayDynamicIndexing", f.shaderStorageImageArrayDynamicIndexing);
  j.boolean("shaderClipDistance", f.shaderClipDistance);
  j.boolean("shaderCullDistance", f.shaderCullDistance);
  j.boolean("shaderFloat64", f.shaderFloat64);
  j.boolean("shaderInt64", f.shaderInt64);
  j.boolean("shaderInt16", f.shaderInt16);
  j.boolean("shaderResourceResidency", f.shaderResourceResidency);
  j.boolean("shaderResourceMinLod", f.shaderResourceMinLod);
  j.boolean("sparseBinding", f.sparseBinding);
  j.boolean("sparseResidencyBuffer", f.sparseResidencyBuffer);
  j.boolean("sparseResidencyImage2D", f.sparseResidencyImage2D);
  j.boolean("sparseResidencyImage3D", f.sparseResidencyImage3D);
  j.boolean("sparseResidencyAliased", f.sparseResidencyAliased);
  j.boolean("variableMultisampleRate", f.variableMultisampleRate);
  j.boolean("inheritedQueries", f.inheritedQueries);
  j.end_object();
}

void build_limits_object(JsonOut& j, const VkPhysicalDeviceLimits& l) {
  j.begin_object();
  j.u32("maxImageDimension1D", l.maxImageDimension1D);
  j.u32("maxImageDimension2D", l.maxImageDimension2D);
  j.u32("maxImageDimension3D", l.maxImageDimension3D);
  j.u32("maxImageDimensionCube", l.maxImageDimensionCube);
  j.u32("maxImageArrayLayers", l.maxImageArrayLayers);
  j.u32("maxTexelBufferElements", l.maxTexelBufferElements);
  j.u32("maxUniformBufferRange", l.maxUniformBufferRange);
  j.u32("maxStorageBufferRange", l.maxStorageBufferRange);
  j.u32("maxPushConstantsSize", l.maxPushConstantsSize);
  j.u32("maxMemoryAllocationCount", l.maxMemoryAllocationCount);
  j.u32("bufferImageGranularity", l.bufferImageGranularity);
  j.u32("maxPerStageDescriptorSamplers", l.maxPerStageDescriptorSamplers);
  j.u32("maxPerStageDescriptorUniformBuffers", l.maxPerStageDescriptorUniformBuffers);
  j.u32("maxPerStageDescriptorStorageBuffers", l.maxPerStageDescriptorStorageBuffers);
  j.u32("maxPerStageDescriptorSampledImages", l.maxPerStageDescriptorSampledImages);
  j.u32("maxPerStageDescriptorStorageImages", l.maxPerStageDescriptorStorageImages);
  j.u32("maxPerStageResources", l.maxPerStageResources);
  j.u32("maxDescriptorSetSamplers", l.maxDescriptorSetSamplers);
  j.u32("maxDescriptorSetUniformBuffers", l.maxDescriptorSetUniformBuffers);
  j.u32("maxDescriptorSetUniformBuffersDynamic", l.maxDescriptorSetUniformBuffersDynamic);
  j.u32("maxDescriptorSetStorageBuffers", l.maxDescriptorSetStorageBuffers);
  j.u32("maxDescriptorSetStorageBuffersDynamic", l.maxDescriptorSetStorageBuffersDynamic);
  j.u32("maxDescriptorSetSampledImages", l.maxDescriptorSetSampledImages);
  j.u32("maxDescriptorSetStorageImages", l.maxDescriptorSetStorageImages);
  j.u32("maxVertexInputAttributes", l.maxVertexInputAttributes);
  j.u32("maxVertexInputBindings", l.maxVertexInputBindings);
  j.u32("maxVertexInputAttributeOffset", l.maxVertexInputAttributeOffset);
  j.u32("maxVertexInputBindingStride", l.maxVertexInputBindingStride);
  j.u32("maxVertexOutputComponents", l.maxVertexOutputComponents);
  j.u32("maxFragmentInputComponents", l.maxFragmentInputComponents);
  j.u32("maxFragmentOutputAttachments", l.maxFragmentOutputAttachments);
  j.u32("maxFragmentCombinedOutputResources", l.maxFragmentCombinedOutputResources);
  j.u32("maxComputeSharedMemorySize", l.maxComputeSharedMemorySize);
  j.u32("maxComputeWorkGroupInvocations", l.maxComputeWorkGroupInvocations);
  j.u32("maxFramebufferWidth", l.maxFramebufferWidth);
  j.u32("maxFramebufferHeight", l.maxFramebufferHeight);
  j.u32("maxFramebufferLayers", l.maxFramebufferLayers);
  j.u32("maxColorAttachments", l.maxColorAttachments);
  j.u32("maxViewportDimensions0", l.maxViewportDimensions[0]);
  j.u32("maxViewportDimensions1", l.maxViewportDimensions[1]);
  j.u32("maxSamplerLodBias", l.maxSamplerLodBias);
  j.dbl("maxSamplerAnisotropy", l.maxSamplerAnisotropy);
  j.u32("maxSamplerAllocationCount", l.maxSamplerAllocationCount);
  j.u32("maxFramebufferColorSampleCounts", l.framebufferColorSampleCounts);
  j.u32("maxFramebufferDepthSampleCounts", l.framebufferDepthSampleCounts);
  j.u32("maxFramebufferStencilSampleCounts", l.framebufferStencilSampleCounts);
  j.u32("framebufferNoAttachmentsSampleCounts", l.framebufferNoAttachmentsSampleCounts);
  j.end_object();
}

void build_memory_object(JsonOut& j, const VkPhysicalDeviceMemoryProperties& mem) {
  j.begin_object();
  j.u32("memoryTypeCount", mem.memoryTypeCount);
  j.u32("memoryHeapCount", mem.memoryHeapCount);
  j.begin_array("types");
  for (uint32_t i = 0; i < mem.memoryTypeCount; ++i) {
    j.next_element();
    j.begin_object();
    j.u32("index", i);
    j.u32("heapIndex", mem.memoryTypes[i].heapIndex);
    j.field("flags", memory_property_array(mem.memoryTypes[i].propertyFlags));
    j.end_object();
  }
  j.end_array();
  j.begin_array("heaps");
  for (uint32_t i = 0; i < mem.memoryHeapCount; ++i) {
    j.next_element();
    j.begin_object();
    j.u32("index", i);
    j.u64("size", mem.memoryHeaps[i].size);
    j.field("flags", memory_heap_flags_array(mem.memoryHeaps[i].flags));
    j.end_object();
  }
  j.end_array();
  j.end_object();
}

}  // namespace

uint64_t baseline_physical_id(VkPhysicalDevice physical) {
  return reinterpret_cast<uintptr_t>(physical);
}

void capture_baseline(DeviceCtx* dev) {
  if (!dev || !dev->inst || !dev->physical) return;
  if (!log_enabled()) return;

  const uint64_t id = baseline_physical_id(dev->physical);
  {
    std::lock_guard<std::mutex> lock(g_baseline_mutex);
    if (!g_done.insert(id).second) return;
  }

  InstanceDispatch& down = dev->inst->down;
  if (!down.GetPhysicalDeviceProperties || !down.GetPhysicalDeviceFeatures) {
    log_line('W', "baseline skipped: instance dispatch missing properties/features");
    return;
  }

  VkPhysicalDeviceProperties props{};
  down.GetPhysicalDeviceProperties(dev->physical, &props);

  VkPhysicalDeviceFeatures features{};
  down.GetPhysicalDeviceFeatures(dev->physical, &features);
  dev->features = features;
  dev->features_valid = true;

  VkPhysicalDeviceMemoryProperties mem{};
  if (down.GetPhysicalDeviceMemoryProperties) {
    down.GetPhysicalDeviceMemoryProperties(dev->physical, &mem);
  }

  VkPhysicalDeviceMaintenance3Properties maintenance{};
  maintenance.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_3_PROPERTIES;
  VkPhysicalDeviceProperties2 props2{};
  props2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
  props2.pNext = &maintenance;
  if (down.GetPhysicalDeviceProperties2) {
    down.GetPhysicalDeviceProperties2(dev->physical, &props2);
  }

  std::vector<VkQueueFamilyProperties> queues;
  if (down.GetPhysicalDeviceQueueFamilyProperties) {
    uint32_t count = 0;
    down.GetPhysicalDeviceQueueFamilyProperties(dev->physical, &count, nullptr);
    queues.resize(count);
    if (count) down.GetPhysicalDeviceQueueFamilyProperties(dev->physical, &count, queues.data());
  }

  std::vector<VkExtensionProperties> extensions;
  if (down.EnumerateDeviceExtensionProperties) {
    uint32_t count = 0;
    if (down.EnumerateDeviceExtensionProperties(dev->physical, nullptr, &count, nullptr) == VK_SUCCESS) {
      extensions.resize(count);
      if (count &&
          down.EnumerateDeviceExtensionProperties(dev->physical, nullptr, &count, extensions.data()) != VK_SUCCESS) {
        extensions.clear();
      }
    }
  }

  JsonOut j;
  j.begin_object();
  j.string("tool", "PVRMINE");
  j.string("kind", "baseline");
  j.u64("ts", now_ms());
  j.u32("pid", static_cast<uint32_t>(process_id()));

  j.key("device");
  j.begin_object();
  j.string("deviceName", props.deviceName);
  j.u32("vendorID", props.vendorID);
  j.u32("deviceID", props.deviceID);
  j.u32("deviceType", props.deviceType);
  j.u32("apiVersion", props.apiVersion);
  j.string("apiVersionText", version_string(props.apiVersion));
  j.u32("driverVersion", props.driverVersion);
  j.string("driverVersionHex", hex_string(props.driverVersion));
  j.string("driverVersionText", version_string(props.driverVersion));
  j.u32("maxFramebufferWidth", props.limits.maxFramebufferWidth);
  j.u64("maxMemoryAllocationSize", maintenance.maxMemoryAllocationSize);
  j.u32("maxPerSetDescriptors", maintenance.maxPerSetDescriptors);
  j.end_object();

  j.field("limits", [&] {
    JsonOut inner;
    build_limits_object(inner, props.limits);
    return inner.str();
  }());
  j.field("features", [&] {
    JsonOut inner;
    build_feature_object(inner, features);
    return inner.str();
  }());
  j.field("memory", [&] {
    JsonOut inner;
    build_memory_object(inner, mem);
    return inner.str();
  }());

  j.begin_array("queueFamilies");
  for (size_t i = 0; i < queues.size(); ++i) {
    j.next_element();
    j.begin_object();
    j.u32("index", static_cast<uint32_t>(i));
    j.field("flags", queue_flags_array(queues[i].queueFlags));
    j.u32("queueCount", queues[i].queueCount);
    j.u32("timestampValidBits", queues[i].timestampValidBits);
    j.u32("minImageTransferGranularityWidth", queues[i].minImageTransferGranularity.width);
    j.u32("minImageTransferGranularityHeight", queues[i].minImageTransferGranularity.height);
    j.u32("minImageTransferGranularityDepth", queues[i].minImageTransferGranularity.depth);
    j.end_object();
  }
  j.end_array();

  j.begin_array("extensions");
  for (const auto& ext : extensions) {
    j.string_element(ext.extensionName);
  }
  j.end_array();

  // Vulkan 1.1/1.2/1.3 optional feature groups, when the driver advertises them.
  if (down.GetPhysicalDeviceFeatures2 &&
      VK_API_VERSION_MINOR(props.apiVersion) >= 1) {
    VkPhysicalDeviceVulkan11Features f11{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES};
    VkPhysicalDeviceVulkan12Features f12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    void* tail = nullptr;
    if (VK_API_VERSION_MINOR(props.apiVersion) >= 1) {
      f2.pNext = &f11;
      tail = &f11;
    }
    if (VK_API_VERSION_MINOR(props.apiVersion) >= 2) {
      f11.pNext = &f12;
      tail = &f12;
    }
    if (VK_API_VERSION_MINOR(props.apiVersion) >= 3) {
      f12.pNext = &f13;
      tail = &f13;
    }
    (void)tail;
    down.GetPhysicalDeviceFeatures2(dev->physical, &f2);

    j.key("features2");
    j.begin_object();
    j.boolean("storageBuffer16BitAccess", f11.storageBuffer16BitAccess);
    j.boolean("uniformAndStorageBuffer16BitAccess", f11.uniformAndStorageBuffer16BitAccess);
    j.boolean("storagePushConstant16", f11.storagePushConstant16);
    j.boolean("storageInputOutput16", f11.storageInputOutput16);
    j.boolean("multiview", f11.multiview);
    j.boolean("shaderDrawParameters", f11.shaderDrawParameters);
    j.boolean("samplerYcbcrConversion", f11.samplerYcbcrConversion);
    j.boolean("timelineSemaphore", f12.timelineSemaphore);
    j.boolean("bufferDeviceAddress", f12.bufferDeviceAddress);
    j.boolean("descriptorIndexing", f12.descriptorIndexing);
    j.boolean("descriptorBindingSampledImageUpdateAfterBind", f12.descriptorBindingSampledImageUpdateAfterBind);
    j.boolean("descriptorBindingStorageBufferUpdateAfterBind", f12.descriptorBindingStorageBufferUpdateAfterBind);
    j.boolean("descriptorBindingPartiallyBound", f12.descriptorBindingPartiallyBound);
    j.boolean("runtimeDescriptorArray", f12.runtimeDescriptorArray);
    j.boolean("shaderSampledImageArrayNonUniformIndexing", f12.shaderSampledImageArrayNonUniformIndexing);
    j.boolean("scalarBlockLayout", f12.scalarBlockLayout);
    j.boolean("uniformBufferStandardLayout", f12.uniformBufferStandardLayout);
    j.boolean("hostQueryReset", f12.hostQueryReset);
    j.boolean("imagelessFramebuffer", f12.imagelessFramebuffer);
    j.boolean("separateDepthStencilLayouts", f12.separateDepthStencilLayouts);
    j.boolean("vulkanMemoryModel", f12.vulkanMemoryModel);
    j.boolean("vulkanMemoryModelDeviceScope", f12.vulkanMemoryModelDeviceScope);
    j.boolean("storageBuffer8BitAccess", f12.storageBuffer8BitAccess);
    j.boolean("uniformAndStorageBuffer8BitAccess", f12.uniformAndStorageBuffer8BitAccess);
    j.boolean("shaderInt8", f12.shaderInt8);
    j.boolean("shaderFloat16", f12.shaderFloat16);
    j.boolean("synchronization2", f13.synchronization2);
    j.boolean("dynamicRendering", f13.dynamicRendering);
    j.boolean("maintenance4", f13.maintenance4);
    j.boolean("shaderZeroInitializeWorkgroupMemory", f13.shaderZeroInitializeWorkgroupMemory);
    j.boolean("robustImageAccess", f13.robustImageAccess);
    j.end_object();
  } else {
    j.field("features2", "{}");
  }

  j.begin_array("formatSupport");
  for (const auto& probe : kProbes) {
    VkFormatProperties fp{};
    if (down.GetPhysicalDeviceFormatProperties) {
      down.GetPhysicalDeviceFormatProperties(dev->physical, probe.format, &fp);
    }
    VkImageFormatProperties ifp{};
    const bool supported = probe_format(down, dev->physical, probe, VK_IMAGE_TYPE_2D,
                                        VK_IMAGE_TILING_OPTIMAL, probe.flags, &ifp);

    j.next_element();
    j.begin_object();
    j.string("format", format_name(probe.format));
    j.string("dxvkUse", probe.dxvk);
    j.string("usage", probe.usage_name);
    j.u32("createFlags", probe.flags);
    j.field("optimalFeatures", feature_list(fp.optimalTilingFeatures));
    j.field("linearFeatures", feature_list(fp.linearTilingFeatures));
    j.field("bufferFeatures", feature_list(fp.bufferFeatures));
    j.boolean("imageSupported", supported);
    if (supported) {
      j.u32("sampleCounts", ifp.sampleCounts);
      j.u32("maxWidth", ifp.maxExtent.width);
      j.u32("maxHeight", ifp.maxExtent.height);
      j.u64("maxResourceSize", ifp.maxResourceSize);
    }
    j.end_object();
  }
  j.end_array();

  j.end_object();

  const std::string payload = j.str();
  const std::string dir = log_dir();
  std::string path;
  if (!dir.empty()) {
    path = dir + "/pvrmine-baseline-" + std::to_string(static_cast<unsigned long long>(id)) + ".json";
    if (!write_file(path, payload.data(), payload.size())) {
      path = "(write failed: " + path + ")";
    }
  }

  log_event("baseline", "captured", "\"file\":" + json_string(path));

  log_line('I', "BXM baseline: device=%s vendor=0x%04x device=0x%04x api=%s driver=%s",
           props.deviceName, props.vendorID, props.deviceID,
           version_string(props.apiVersion).c_str(),
           version_string(props.driverVersion).c_str());
  log_line('I', "BXM limits: storageBuffer=%u uniformBuffer=%u maxAllocSize=%llu "
                "sampledImgs/stage=%u storageImgs/stage=%u colorAttachments=%u",
           props.limits.maxStorageBufferRange, props.limits.maxUniformBufferRange,
           static_cast<unsigned long long>(maintenance.maxMemoryAllocationSize),
           props.limits.maxPerStageDescriptorSampledImages,
           props.limits.maxPerStageDescriptorStorageImages,
           props.limits.maxColorAttachments);
  log_line('I', "BXM features: BC=%d ETC2=%d ASTC=%d int64=%d float64=%d int16=%d "
                "storageImageRO=%d storageImageWO=%d sync2=%s",
           features.textureCompressionBC, features.textureCompressionETC2,
           features.textureCompressionASTC_LDR, features.shaderInt64,
           features.shaderFloat64, features.shaderInt16,
           features.shaderStorageImageReadWithoutFormat,
           features.shaderStorageImageWriteWithoutFormat,
           down.GetPhysicalDeviceFeatures2 ? "see json" : "unknown");
  log_line('I', "BXM memory: %u types, %u heaps; baseline json=%s",
           mem.memoryTypeCount, mem.memoryHeapCount,
           path.empty() ? "(disabled)" : path.c_str());
}

}  // namespace pvrmine
