#pragma once

#include "core/context.h"

namespace pvrmine {

// Called by both entry points right after the instance/device was created.
void on_instance_created(InstanceCtx* inst);
void on_device_created(DeviceCtx* dev);

// Shared, loader-agnostic implementations. The layer and the proxy are thin
// wrappers that only resolve DeviceCtx and forward here.
VkResult hook_create_image(DeviceCtx* dev, const VkImageCreateInfo* create_info,
                           const VkAllocationCallbacks* allocator, VkImage* image);
void hook_destroy_image(DeviceCtx* dev, VkImage image, const VkAllocationCallbacks* allocator);
VkResult hook_create_shader_module(DeviceCtx* dev, const VkShaderModuleCreateInfo* create_info,
                                   const VkAllocationCallbacks* allocator, VkShaderModule* module);
void hook_destroy_shader_module(DeviceCtx* dev, VkShaderModule module,
                                const VkAllocationCallbacks* allocator);
void hook_cmd_pipeline_barrier(DeviceCtx* dev, VkCommandBuffer cmd,
                               VkPipelineStageFlags src_stage, VkPipelineStageFlags dst_stage,
                               VkDependencyFlags dependency_flags, uint32_t memory_barrier_count,
                               const VkMemoryBarrier* memory_barriers,
                               uint32_t buffer_barrier_count,
                               const VkBufferMemoryBarrier* buffer_barriers,
                               uint32_t image_barrier_count,
                               const VkImageMemoryBarrier* image_barriers);
void hook_cmd_pipeline_barrier2(DeviceCtx* dev, VkCommandBuffer cmd,
                                const VkDependencyInfo* dependency_info);
VkResult hook_queue_submit(DeviceCtx* dev, VkQueue queue, uint32_t submit_count,
                           const VkSubmitInfo* submits, VkFence fence);
VkResult hook_queue_submit2(DeviceCtx* dev, VkQueue queue, uint32_t submit_count,
                            const VkSubmitInfo2* submits, VkFence fence);
VkResult hook_queue_present(DeviceCtx* dev, VkQueue queue, const VkPresentInfoKHR* present_info);
VkResult hook_create_swapchain(DeviceCtx* dev, const VkSwapchainCreateInfoKHR* create_info,
                               const VkAllocationCallbacks* allocator, VkSwapchainKHR* swapchain);
VkResult hook_allocate_memory(DeviceCtx* dev, const VkMemoryAllocateInfo* alloc_info,
                              const VkAllocationCallbacks* allocator, VkDeviceMemory* memory);
void hook_free_memory(DeviceCtx* dev, VkDeviceMemory memory, const VkAllocationCallbacks* allocator);

}  // namespace pvrmine
