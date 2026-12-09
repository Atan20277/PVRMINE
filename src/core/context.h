#pragma once

#include "vulkan/vulkan.h"

#include <atomic>
#include <cstdint>
#include <string>

namespace pvrmine {

struct InstanceDispatch {
  PFN_vkGetInstanceProcAddr gipa = nullptr;
  PFN_vkGetDeviceProcAddr gdpa = nullptr;

  PFN_vkDestroyInstance DestroyInstance = nullptr;
  PFN_vkCreateDevice CreateDevice = nullptr;
  PFN_vkEnumeratePhysicalDevices EnumeratePhysicalDevices = nullptr;
  PFN_vkGetPhysicalDeviceProperties GetPhysicalDeviceProperties = nullptr;
  PFN_vkGetPhysicalDeviceFeatures GetPhysicalDeviceFeatures = nullptr;
  PFN_vkGetPhysicalDeviceMemoryProperties GetPhysicalDeviceMemoryProperties = nullptr;
  PFN_vkGetPhysicalDeviceQueueFamilyProperties GetPhysicalDeviceQueueFamilyProperties = nullptr;
  PFN_vkGetPhysicalDeviceFormatProperties GetPhysicalDeviceFormatProperties = nullptr;
  PFN_vkGetPhysicalDeviceImageFormatProperties GetPhysicalDeviceImageFormatProperties = nullptr;
  PFN_vkEnumerateDeviceExtensionProperties EnumerateDeviceExtensionProperties = nullptr;

  PFN_vkGetPhysicalDeviceProperties2 GetPhysicalDeviceProperties2 = nullptr;
  PFN_vkGetPhysicalDeviceFeatures2 GetPhysicalDeviceFeatures2 = nullptr;
  PFN_vkGetPhysicalDeviceMemoryProperties2 GetPhysicalDeviceMemoryProperties2 = nullptr;
  PFN_vkGetPhysicalDeviceImageFormatProperties2 GetPhysicalDeviceImageFormatProperties2 = nullptr;

  PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR GetPhysicalDeviceSurfaceCapabilitiesKHR = nullptr;
  PFN_vkGetPhysicalDeviceSurfaceFormatsKHR GetPhysicalDeviceSurfaceFormatsKHR = nullptr;
  PFN_vkGetPhysicalDeviceSurfacePresentModesKHR GetPhysicalDeviceSurfacePresentModesKHR = nullptr;
};

struct DeviceDispatch {
  PFN_vkDestroyDevice DestroyDevice = nullptr;
  PFN_vkCreateImage CreateImage = nullptr;
  PFN_vkDestroyImage DestroyImage = nullptr;
  PFN_vkCreateShaderModule CreateShaderModule = nullptr;
  PFN_vkDestroyShaderModule DestroyShaderModule = nullptr;
  PFN_vkCmdPipelineBarrier CmdPipelineBarrier = nullptr;
  PFN_vkCmdPipelineBarrier2 CmdPipelineBarrier2 = nullptr;
  PFN_vkQueueSubmit QueueSubmit = nullptr;
  PFN_vkQueueSubmit2 QueueSubmit2 = nullptr;
  PFN_vkQueuePresentKHR QueuePresentKHR = nullptr;
  PFN_vkCreateSwapchainKHR CreateSwapchainKHR = nullptr;
  PFN_vkAllocateMemory AllocateMemory = nullptr;
  PFN_vkFreeMemory FreeMemory = nullptr;
};

struct InstanceCtx {
  VkInstance instance = VK_NULL_HANDLE;
  bool proxy = false;
  bool icd = false;
  InstanceDispatch down;
  PFN_vkCreateDevice down_create_device = nullptr;

  // Loader-chain callback for vkGetPhysicalDeviceProcAddr (layer mode only).
  PFN_vkVoidFunction (*GetPhysicalDeviceProcAddr)(VkInstance, const char*) = nullptr;
};

struct DeviceCtx {
  VkDevice device = VK_NULL_HANDLE;
  VkPhysicalDevice physical = VK_NULL_HANDLE;
  VkInstance instance = VK_NULL_HANDLE;
  InstanceCtx* inst = nullptr;
  bool proxy = false;
  bool icd = false;
  DeviceDispatch down;

  // Next-layer (layer mode) or real-loader (proxy mode) device proc addr.
  PFN_vkGetDeviceProcAddr gdpa = nullptr;

  VkPhysicalDeviceFeatures features{};
  bool features_valid = false;

  std::atomic<uint64_t> images{0};
  std::atomic<uint64_t> shaders{0};
  std::atomic<uint64_t> barriers{0};
  std::atomic<uint64_t> submits{0};
  std::atomic<uint64_t> presents{0};
  std::atomic<uint64_t> allocations{0};
};

void register_instance(InstanceCtx* ctx);
void unregister_instance(VkInstance instance);
InstanceCtx* find_instance(VkInstance instance);

void register_device(DeviceCtx* ctx);
void unregister_device(VkDevice device);
DeviceCtx* find_device(VkDevice device);

// M0 convenience for dispatch functions that only receive a child handle
// (command buffer, queue). Winlator/DXVK uses one device per process; the
// analyzer still keys every record by device and shader hash.
InstanceCtx* first_instance();
DeviceCtx* first_device();

// Resolves the down function pointers used by the shared hooks. The caller
// must have filled InstanceCtx::down.gipa/gdpa already.
void build_instance_dispatch(InstanceCtx& inst);
void build_device_dispatch(DeviceCtx& dev);

// True when a device-level function is safe to intercept (the down pointer
// exists). Used by both the layer and the proxy GetDeviceProcAddr.
bool device_hook_available(const DeviceCtx& dev, const char* name);

}  // namespace pvrmine
