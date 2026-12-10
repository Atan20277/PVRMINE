#include "core/context.h"

#include <cstring>
#include <mutex>
#include <unordered_map>

namespace pvrmine {
namespace {

std::mutex g_mutex;
std::unordered_map<VkInstance, InstanceCtx*> g_instances;
std::unordered_map<VkDevice, DeviceCtx*> g_devices;

template <typename T>
T resolve(PFN_vkGetInstanceProcAddr gipa, VkInstance instance, const char* name) {
  if (!gipa) return nullptr;
  return reinterpret_cast<T>(gipa(instance, name));
}

template <typename T>
T resolve_device(PFN_vkGetDeviceProcAddr gdpa, VkDevice device, const char* name) {
  if (!gdpa) return nullptr;
  return reinterpret_cast<T>(gdpa(device, name));
}

}  // namespace

void register_instance(InstanceCtx* ctx) {
  if (!ctx || ctx->instance == VK_NULL_HANDLE) return;
  std::lock_guard<std::mutex> lock(g_mutex);
  g_instances[ctx->instance] = ctx;
}

void unregister_instance(VkInstance instance) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_instances.erase(instance);
}

InstanceCtx* find_instance(VkInstance instance) {
  std::lock_guard<std::mutex> lock(g_mutex);
  auto it = g_instances.find(instance);
  return it == g_instances.end() ? nullptr : it->second;
}

void register_device(DeviceCtx* ctx) {
  if (!ctx || ctx->device == VK_NULL_HANDLE) return;
  std::lock_guard<std::mutex> lock(g_mutex);
  g_devices[ctx->device] = ctx;
}

void unregister_device(VkDevice device) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_devices.erase(device);
}

DeviceCtx* find_device(VkDevice device) {
  std::lock_guard<std::mutex> lock(g_mutex);
  auto it = g_devices.find(device);
  return it == g_devices.end() ? nullptr : it->second;
}

InstanceCtx* first_instance() {
  std::lock_guard<std::mutex> lock(g_mutex);
  if (g_instances.empty()) return nullptr;
  return g_instances.begin()->second;
}

DeviceCtx* first_device() {
  std::lock_guard<std::mutex> lock(g_mutex);
  if (g_devices.empty()) return nullptr;
  return g_devices.begin()->second;
}

void build_instance_dispatch(InstanceCtx& inst) {
  InstanceDispatch& down = inst.down;
  const PFN_vkGetInstanceProcAddr gipa = down.gipa;
  const VkInstance instance = inst.instance;
  if (!gipa) return;

  down.DestroyInstance = resolve<PFN_vkDestroyInstance>(gipa, instance, "vkDestroyInstance");
  down.CreateDevice = resolve<PFN_vkCreateDevice>(gipa, instance, "vkCreateDevice");
  down.EnumeratePhysicalDevices =
      resolve<PFN_vkEnumeratePhysicalDevices>(gipa, instance, "vkEnumeratePhysicalDevices");
  down.GetPhysicalDeviceProperties =
      resolve<PFN_vkGetPhysicalDeviceProperties>(gipa, instance, "vkGetPhysicalDeviceProperties");
  down.GetPhysicalDeviceFeatures =
      resolve<PFN_vkGetPhysicalDeviceFeatures>(gipa, instance, "vkGetPhysicalDeviceFeatures");
  down.GetPhysicalDeviceMemoryProperties =
      resolve<PFN_vkGetPhysicalDeviceMemoryProperties>(gipa, instance, "vkGetPhysicalDeviceMemoryProperties");
  down.GetPhysicalDeviceQueueFamilyProperties =
      resolve<PFN_vkGetPhysicalDeviceQueueFamilyProperties>(gipa, instance,
                                                            "vkGetPhysicalDeviceQueueFamilyProperties");
  down.GetPhysicalDeviceFormatProperties =
      resolve<PFN_vkGetPhysicalDeviceFormatProperties>(gipa, instance, "vkGetPhysicalDeviceFormatProperties");
  down.GetPhysicalDeviceImageFormatProperties = resolve<PFN_vkGetPhysicalDeviceImageFormatProperties>(
      gipa, instance, "vkGetPhysicalDeviceImageFormatProperties");
  down.EnumerateDeviceExtensionProperties = resolve<PFN_vkEnumerateDeviceExtensionProperties>(
      gipa, instance, "vkEnumerateDeviceExtensionProperties");

  down.GetPhysicalDeviceProperties2 =
      resolve<PFN_vkGetPhysicalDeviceProperties2>(gipa, instance, "vkGetPhysicalDeviceProperties2");
  if (!down.GetPhysicalDeviceProperties2) {
    down.GetPhysicalDeviceProperties2 =
        resolve<PFN_vkGetPhysicalDeviceProperties2>(gipa, instance, "vkGetPhysicalDeviceProperties2KHR");
  }
  down.GetPhysicalDeviceFeatures2 =
      resolve<PFN_vkGetPhysicalDeviceFeatures2>(gipa, instance, "vkGetPhysicalDeviceFeatures2");
  if (!down.GetPhysicalDeviceFeatures2) {
    down.GetPhysicalDeviceFeatures2 =
        resolve<PFN_vkGetPhysicalDeviceFeatures2>(gipa, instance, "vkGetPhysicalDeviceFeatures2KHR");
  }
  down.GetPhysicalDeviceMemoryProperties2 = resolve<PFN_vkGetPhysicalDeviceMemoryProperties2>(
      gipa, instance, "vkGetPhysicalDeviceMemoryProperties2");
  if (!down.GetPhysicalDeviceMemoryProperties2) {
    down.GetPhysicalDeviceMemoryProperties2 = resolve<PFN_vkGetPhysicalDeviceMemoryProperties2>(
        gipa, instance, "vkGetPhysicalDeviceMemoryProperties2KHR");
  }
  down.GetPhysicalDeviceImageFormatProperties2 = resolve<PFN_vkGetPhysicalDeviceImageFormatProperties2>(
      gipa, instance, "vkGetPhysicalDeviceImageFormatProperties2");
  if (!down.GetPhysicalDeviceImageFormatProperties2) {
    down.GetPhysicalDeviceImageFormatProperties2 = resolve<PFN_vkGetPhysicalDeviceImageFormatProperties2>(
        gipa, instance, "vkGetPhysicalDeviceImageFormatProperties2KHR");
  }

  down.GetPhysicalDeviceSurfaceCapabilitiesKHR = resolve<PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR>(
      gipa, instance, "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
  down.GetPhysicalDeviceSurfaceFormatsKHR = resolve<PFN_vkGetPhysicalDeviceSurfaceFormatsKHR>(
      gipa, instance, "vkGetPhysicalDeviceSurfaceFormatsKHR");
  down.GetPhysicalDeviceSurfaceFormats2KHR = resolve<PFN_vkGetPhysicalDeviceSurfaceFormats2KHR>(
      gipa, instance, "vkGetPhysicalDeviceSurfaceFormats2KHR");
  down.GetPhysicalDeviceSurfacePresentModesKHR = resolve<PFN_vkGetPhysicalDeviceSurfacePresentModesKHR>(
      gipa, instance, "vkGetPhysicalDeviceSurfacePresentModesKHR");
}

void build_device_dispatch(DeviceCtx& dev) {
  InstanceCtx* inst = dev.inst;
  if (!inst) return;

  auto dev_fn = [&](const char* name) -> PFN_vkVoidFunction {
    if (dev.gdpa) {
      if (auto fn = dev.gdpa(dev.device, name)) return fn;
    }
    if (inst->down.gdpa) {
      if (auto fn = inst->down.gdpa(dev.device, name)) return fn;
    }
    if (inst->down.gipa) return inst->down.gipa(dev.instance, name);
    return nullptr;
  };

  dev.down.DestroyDevice = reinterpret_cast<PFN_vkDestroyDevice>(dev_fn("vkDestroyDevice"));
  dev.down.CreateImage = reinterpret_cast<PFN_vkCreateImage>(dev_fn("vkCreateImage"));
  dev.down.DestroyImage = reinterpret_cast<PFN_vkDestroyImage>(dev_fn("vkDestroyImage"));
  dev.down.CreateShaderModule =
      reinterpret_cast<PFN_vkCreateShaderModule>(dev_fn("vkCreateShaderModule"));
  dev.down.DestroyShaderModule =
      reinterpret_cast<PFN_vkDestroyShaderModule>(dev_fn("vkDestroyShaderModule"));
  dev.down.CmdPipelineBarrier =
      reinterpret_cast<PFN_vkCmdPipelineBarrier>(dev_fn("vkCmdPipelineBarrier"));
  dev.down.CmdPipelineBarrier2 =
      reinterpret_cast<PFN_vkCmdPipelineBarrier2>(dev_fn("vkCmdPipelineBarrier2"));
  if (!dev.down.CmdPipelineBarrier2) {
    dev.down.CmdPipelineBarrier2 = reinterpret_cast<PFN_vkCmdPipelineBarrier2>(
        dev_fn("vkCmdPipelineBarrier2KHR"));
  }
  dev.down.QueueSubmit = reinterpret_cast<PFN_vkQueueSubmit>(dev_fn("vkQueueSubmit"));
  dev.down.QueueSubmit2 = reinterpret_cast<PFN_vkQueueSubmit2>(dev_fn("vkQueueSubmit2"));
  if (!dev.down.QueueSubmit2) {
    dev.down.QueueSubmit2 =
        reinterpret_cast<PFN_vkQueueSubmit2>(dev_fn("vkQueueSubmit2KHR"));
  }
  dev.down.QueuePresentKHR =
      reinterpret_cast<PFN_vkQueuePresentKHR>(dev_fn("vkQueuePresentKHR"));
  dev.down.CreateSwapchainKHR =
      reinterpret_cast<PFN_vkCreateSwapchainKHR>(dev_fn("vkCreateSwapchainKHR"));
  dev.down.DestroySwapchainKHR =
      reinterpret_cast<PFN_vkDestroySwapchainKHR>(dev_fn("vkDestroySwapchainKHR"));
  dev.down.GetDeviceQueue =
      reinterpret_cast<PFN_vkGetDeviceQueue>(dev_fn("vkGetDeviceQueue"));
  dev.down.GetDeviceQueue2 =
      reinterpret_cast<PFN_vkGetDeviceQueue2>(dev_fn("vkGetDeviceQueue2"));
  dev.down.AllocateMemory =
      reinterpret_cast<PFN_vkAllocateMemory>(dev_fn("vkAllocateMemory"));
  dev.down.FreeMemory = reinterpret_cast<PFN_vkFreeMemory>(dev_fn("vkFreeMemory"));

  dev.down.GetSwapchainImagesKHR =
      reinterpret_cast<PFN_vkGetSwapchainImagesKHR>(dev_fn("vkGetSwapchainImagesKHR"));
  dev.down.CreateCommandPool =
      reinterpret_cast<PFN_vkCreateCommandPool>(dev_fn("vkCreateCommandPool"));
  dev.down.DestroyCommandPool =
      reinterpret_cast<PFN_vkDestroyCommandPool>(dev_fn("vkDestroyCommandPool"));
  dev.down.AllocateCommandBuffers =
      reinterpret_cast<PFN_vkAllocateCommandBuffers>(dev_fn("vkAllocateCommandBuffers"));
  dev.down.FreeCommandBuffers =
      reinterpret_cast<PFN_vkFreeCommandBuffers>(dev_fn("vkFreeCommandBuffers"));
  dev.down.BeginCommandBuffer =
      reinterpret_cast<PFN_vkBeginCommandBuffer>(dev_fn("vkBeginCommandBuffer"));
  dev.down.EndCommandBuffer =
      reinterpret_cast<PFN_vkEndCommandBuffer>(dev_fn("vkEndCommandBuffer"));
  dev.down.ResetCommandBuffer =
      reinterpret_cast<PFN_vkResetCommandBuffer>(dev_fn("vkResetCommandBuffer"));
  dev.down.CmdCopyImageToBuffer =
      reinterpret_cast<PFN_vkCmdCopyImageToBuffer>(dev_fn("vkCmdCopyImageToBuffer"));
  dev.down.CreateBuffer = reinterpret_cast<PFN_vkCreateBuffer>(dev_fn("vkCreateBuffer"));
  dev.down.DestroyBuffer = reinterpret_cast<PFN_vkDestroyBuffer>(dev_fn("vkDestroyBuffer"));
  dev.down.GetBufferMemoryRequirements =
      reinterpret_cast<PFN_vkGetBufferMemoryRequirements>(dev_fn("vkGetBufferMemoryRequirements"));
  dev.down.BindBufferMemory =
      reinterpret_cast<PFN_vkBindBufferMemory>(dev_fn("vkBindBufferMemory"));
  dev.down.CreateFence = reinterpret_cast<PFN_vkCreateFence>(dev_fn("vkCreateFence"));
  dev.down.DestroyFence = reinterpret_cast<PFN_vkDestroyFence>(dev_fn("vkDestroyFence"));
  dev.down.WaitForFences = reinterpret_cast<PFN_vkWaitForFences>(dev_fn("vkWaitForFences"));
  dev.down.ResetFences = reinterpret_cast<PFN_vkResetFences>(dev_fn("vkResetFences"));
  dev.down.MapMemory = reinterpret_cast<PFN_vkMapMemory>(dev_fn("vkMapMemory"));
  dev.down.UnmapMemory = reinterpret_cast<PFN_vkUnmapMemory>(dev_fn("vkUnmapMemory"));
  dev.down.QueueWaitIdle = reinterpret_cast<PFN_vkQueueWaitIdle>(dev_fn("vkQueueWaitIdle"));

  dev.down.CreateGraphicsPipelines =
      reinterpret_cast<PFN_vkCreateGraphicsPipelines>(dev_fn("vkCreateGraphicsPipelines"));
  dev.down.CreateComputePipelines =
      reinterpret_cast<PFN_vkCreateComputePipelines>(dev_fn("vkCreateComputePipelines"));
  dev.down.DestroyPipeline =
      reinterpret_cast<PFN_vkDestroyPipeline>(dev_fn("vkDestroyPipeline"));
  dev.down.CmdBindPipeline =
      reinterpret_cast<PFN_vkCmdBindPipeline>(dev_fn("vkCmdBindPipeline"));
  dev.down.CmdDraw = reinterpret_cast<PFN_vkCmdDraw>(dev_fn("vkCmdDraw"));
  dev.down.CmdDrawIndexed =
      reinterpret_cast<PFN_vkCmdDrawIndexed>(dev_fn("vkCmdDrawIndexed"));
  dev.down.CmdDrawIndirect =
      reinterpret_cast<PFN_vkCmdDrawIndirect>(dev_fn("vkCmdDrawIndirect"));
  dev.down.CmdDrawIndexedIndirect =
      reinterpret_cast<PFN_vkCmdDrawIndexedIndirect>(dev_fn("vkCmdDrawIndexedIndirect"));
  dev.down.CmdDispatch = reinterpret_cast<PFN_vkCmdDispatch>(dev_fn("vkCmdDispatch"));
  dev.down.CmdBindDescriptorSets =
      reinterpret_cast<PFN_vkCmdBindDescriptorSets>(dev_fn("vkCmdBindDescriptorSets"));
  dev.down.CmdPushConstants =
      reinterpret_cast<PFN_vkCmdPushConstants>(dev_fn("vkCmdPushConstants"));
  dev.down.CreateSampler = reinterpret_cast<PFN_vkCreateSampler>(dev_fn("vkCreateSampler"));
  dev.down.CreateImageView = reinterpret_cast<PFN_vkCreateImageView>(dev_fn("vkCreateImageView"));
  dev.down.DestroyImageView =
      reinterpret_cast<PFN_vkDestroyImageView>(dev_fn("vkDestroyImageView"));
  dev.down.CmdBindVertexBuffers =
      reinterpret_cast<PFN_vkCmdBindVertexBuffers>(dev_fn("vkCmdBindVertexBuffers"));
  dev.down.CmdBindVertexBuffers2 =
      reinterpret_cast<PFN_vkCmdBindVertexBuffers2>(dev_fn("vkCmdBindVertexBuffers2"));
  if (!dev.down.CmdBindVertexBuffers2) {
    dev.down.CmdBindVertexBuffers2 = reinterpret_cast<PFN_vkCmdBindVertexBuffers2>(
        dev_fn("vkCmdBindVertexBuffers2EXT"));
  }
  dev.down.CmdBindIndexBuffer =
      reinterpret_cast<PFN_vkCmdBindIndexBuffer>(dev_fn("vkCmdBindIndexBuffer"));
  dev.down.CmdDrawIndirectCount =
      reinterpret_cast<PFN_vkCmdDrawIndirectCount>(dev_fn("vkCmdDrawIndirectCount"));
  if (!dev.down.CmdDrawIndirectCount) {
    dev.down.CmdDrawIndirectCount = reinterpret_cast<PFN_vkCmdDrawIndirectCount>(
        dev_fn("vkCmdDrawIndirectCountKHR"));
  }
  dev.down.CmdDrawIndexedIndirectCount =
      reinterpret_cast<PFN_vkCmdDrawIndexedIndirectCount>(dev_fn("vkCmdDrawIndexedIndirectCount"));
  if (!dev.down.CmdDrawIndexedIndirectCount) {
    dev.down.CmdDrawIndexedIndirectCount = reinterpret_cast<PFN_vkCmdDrawIndexedIndirectCount>(
        dev_fn("vkCmdDrawIndexedIndirectCountKHR"));
  }
  dev.down.UpdateDescriptorSets =
      reinterpret_cast<PFN_vkUpdateDescriptorSets>(dev_fn("vkUpdateDescriptorSets"));
  dev.down.DeviceWaitIdle =
      reinterpret_cast<PFN_vkDeviceWaitIdle>(dev_fn("vkDeviceWaitIdle"));
}

bool device_hook_available(const DeviceCtx& dev, const char* name) {
  if (!name) return false;
  if (!std::strcmp(name, "vkDestroyDevice")) return dev.down.DestroyDevice != nullptr;
  if (!std::strcmp(name, "vkCreateImage")) return dev.down.CreateImage != nullptr;
  if (!std::strcmp(name, "vkDestroyImage")) return dev.down.DestroyImage != nullptr;
  if (!std::strcmp(name, "vkCreateShaderModule")) return dev.down.CreateShaderModule != nullptr;
  if (!std::strcmp(name, "vkDestroyShaderModule")) return dev.down.DestroyShaderModule != nullptr;
  if (!std::strcmp(name, "vkCmdPipelineBarrier")) return dev.down.CmdPipelineBarrier != nullptr;
  if (!std::strcmp(name, "vkCmdPipelineBarrier2")) return dev.down.CmdPipelineBarrier2 != nullptr;
  if (!std::strcmp(name, "vkCmdPipelineBarrier2KHR")) return dev.down.CmdPipelineBarrier2 != nullptr;
  if (!std::strcmp(name, "vkQueueSubmit")) return dev.down.QueueSubmit != nullptr;
  if (!std::strcmp(name, "vkQueueSubmit2")) return dev.down.QueueSubmit2 != nullptr;
  if (!std::strcmp(name, "vkQueueSubmit2KHR")) return dev.down.QueueSubmit2 != nullptr;
  if (!std::strcmp(name, "vkQueuePresentKHR")) return dev.down.QueuePresentKHR != nullptr;
  if (!std::strcmp(name, "vkCreateSwapchainKHR")) return dev.down.CreateSwapchainKHR != nullptr;
  if (!std::strcmp(name, "vkDestroySwapchainKHR")) return dev.down.DestroySwapchainKHR != nullptr;
  if (!std::strcmp(name, "vkCreateGraphicsPipelines"))
    return dev.down.CreateGraphicsPipelines != nullptr;
  if (!std::strcmp(name, "vkCreateComputePipelines"))
    return dev.down.CreateComputePipelines != nullptr;
  if (!std::strcmp(name, "vkDestroyPipeline")) return dev.down.DestroyPipeline != nullptr;
  if (!std::strcmp(name, "vkCmdBindPipeline")) return dev.down.CmdBindPipeline != nullptr;
  if (!std::strcmp(name, "vkCmdDraw")) return dev.down.CmdDraw != nullptr;
  if (!std::strcmp(name, "vkCmdDrawIndexed")) return dev.down.CmdDrawIndexed != nullptr;
  if (!std::strcmp(name, "vkCmdDrawIndirect")) return dev.down.CmdDrawIndirect != nullptr;
  if (!std::strcmp(name, "vkCmdDrawIndexedIndirect"))
    return dev.down.CmdDrawIndexedIndirect != nullptr;
  if (!std::strcmp(name, "vkCmdDispatch")) return dev.down.CmdDispatch != nullptr;
  if (!std::strcmp(name, "vkCmdBindDescriptorSets"))
    return dev.down.CmdBindDescriptorSets != nullptr;
  if (!std::strcmp(name, "vkCmdPushConstants")) return dev.down.CmdPushConstants != nullptr;
  if (!std::strcmp(name, "vkCreateSampler")) return dev.down.CreateSampler != nullptr;
  if (!std::strcmp(name, "vkCreateImageView")) return dev.down.CreateImageView != nullptr;
  if (!std::strcmp(name, "vkDestroyImageView")) return dev.down.DestroyImageView != nullptr;
  if (!std::strcmp(name, "vkCmdBindVertexBuffers"))
    return dev.down.CmdBindVertexBuffers != nullptr;
  if (!std::strcmp(name, "vkCmdBindIndexBuffer")) return dev.down.CmdBindIndexBuffer != nullptr;
  if (!std::strcmp(name, "vkDeviceWaitIdle")) return dev.down.DeviceWaitIdle != nullptr;
  if (!std::strcmp(name, "vkGetDeviceQueue")) return dev.down.GetDeviceQueue != nullptr;
  if (!std::strcmp(name, "vkGetDeviceQueue2")) return dev.down.GetDeviceQueue2 != nullptr;
  if (!std::strcmp(name, "vkAllocateMemory")) return dev.down.AllocateMemory != nullptr;
  return false;
}

}  // namespace pvrmine
