#pragma once

#include "core/context.h"
#include "core/quirks.h"

namespace pvrmine {

// The loader asks a layer for its own device extensions by passing the layer
// name. Keep the name in one place so the layer and the core hooks agree.
constexpr char kLayerName[] = "VK_LAYER_PVRMINE_interceptor";

// Called by both entry points right after the instance/device was created.
void on_instance_created(InstanceCtx* inst);
void on_device_created(DeviceCtx* dev);

// M1 capability shaping. These wrap the instance-level queries DXVK uses to
// decide which code paths to take. They forward to the real driver first and
// only modify the returned structures.
void hook_get_physical_device_properties(InstanceCtx* inst, VkPhysicalDevice physical,
                                         VkPhysicalDeviceProperties* props);
void hook_get_physical_device_properties2(InstanceCtx* inst, VkPhysicalDevice physical,
                                          VkPhysicalDeviceProperties2* props);
void hook_get_physical_device_features2(InstanceCtx* inst, VkPhysicalDevice physical,
                                        VkPhysicalDeviceFeatures2* features);
void hook_get_physical_device_memory_properties2(InstanceCtx* inst, VkPhysicalDevice physical,
                                                 VkPhysicalDeviceMemoryProperties2* props);VkResult hook_enumerate_device_extension_properties(InstanceCtx* inst, VkPhysicalDevice physical,
                                                    const char* layer_name, uint32_t* count,
                                                    VkExtensionProperties* properties);

// M2: surface format shaping. Both entry points reorder and (optionally) hide
// formats so DXVK cannot pick a format the PowerVR WSI mishandles.
VkResult hook_get_physical_device_surface_formats(InstanceCtx* inst, VkPhysicalDevice physical,
                                                  VkSurfaceKHR surface, uint32_t* count,
                                                  VkSurfaceFormatKHR* formats);
VkResult hook_get_physical_device_surface_formats2(InstanceCtx* inst, VkPhysicalDevice physical,
                                                   const VkPhysicalDeviceSurfaceInfo2KHR* info,
                                                   uint32_t* count,
                                                   VkSurfaceFormat2KHR* formats);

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
void hook_destroy_swapchain(DeviceCtx* dev, VkSwapchainKHR swapchain,
                            const VkAllocationCallbacks* allocator);
void hook_on_device_destroy(DeviceCtx* dev);

// M3 pipeline/draw instrumentation. Pipelines are recorded with their stage
// shader hashes at creation; draws are aggregated per pipeline and flushed
// as draw/summary events on present.
VkResult hook_create_graphics_pipelines(DeviceCtx* dev, VkPipelineCache cache,
                                        uint32_t count,
                                        const VkGraphicsPipelineCreateInfo* infos,
                                        const VkAllocationCallbacks* allocator,
                                        VkPipeline* pipelines);
VkResult hook_create_compute_pipelines(DeviceCtx* dev, VkPipelineCache cache, uint32_t count,
                                       const VkComputePipelineCreateInfo* infos,
                                       const VkAllocationCallbacks* allocator,
                                       VkPipeline* pipelines);
void hook_destroy_pipeline(DeviceCtx* dev, VkPipeline pipeline,
                           const VkAllocationCallbacks* allocator);
void hook_cmd_bind_pipeline(DeviceCtx* dev, VkCommandBuffer cmd, VkPipelineBindPoint bind_point,
                            VkPipeline pipeline);
void hook_cmd_draw(DeviceCtx* dev, VkCommandBuffer cmd, uint32_t vertex_count,
                   uint32_t instance_count, uint32_t first_vertex, uint32_t first_instance);
void hook_cmd_draw_indexed(DeviceCtx* dev, VkCommandBuffer cmd, uint32_t index_count,
                           uint32_t instance_count, uint32_t first_index, int32_t vertex_offset,
                           uint32_t first_instance);
void hook_cmd_draw_indirect(DeviceCtx* dev, VkCommandBuffer cmd, VkBuffer buffer,
                            VkDeviceSize offset, uint32_t draw_count, uint32_t stride);
void hook_cmd_draw_indexed_indirect(DeviceCtx* dev, VkCommandBuffer cmd, VkBuffer buffer,
                                    VkDeviceSize offset, uint32_t draw_count, uint32_t stride);
void hook_cmd_dispatch(DeviceCtx* dev, VkCommandBuffer cmd, uint32_t group_count_x,
                       uint32_t group_count_y, uint32_t group_count_z);
void hook_cmd_bind_descriptor_sets(DeviceCtx* dev, VkCommandBuffer cmd,
                                   VkPipelineBindPoint bind_point, VkPipelineLayout layout,
                                   uint32_t first_set, uint32_t descriptor_set_count,
                                   const VkDescriptorSet* descriptor_sets,
                                   uint32_t dynamic_offset_count,
                                   const uint32_t* dynamic_offsets);
void hook_cmd_push_constants(DeviceCtx* dev, VkCommandBuffer cmd, VkPipelineLayout layout,
                             VkShaderStageFlags stage_flags, uint32_t offset, uint32_t size,
                             const void* values);
VkResult hook_create_sampler(DeviceCtx* dev, const VkSamplerCreateInfo* create_info,
                             const VkAllocationCallbacks* allocator, VkSampler* sampler);

// M3.2: queue-family bookkeeping and image-view / vertex-input diagnostics.
// `note_device_queues` is called from vkCreateDevice while the create info is
// still alive; it records which queue families the application actually
// enabled, so the dump never guesses.
void note_device_queues(DeviceCtx* dev, const VkDeviceCreateInfo* create_info);
uint32_t queue_family_for(DeviceCtx* dev, VkQueue queue);
void hook_get_device_queue(DeviceCtx* dev, uint32_t family_index, uint32_t queue_index,
                           VkQueue* queue);
void hook_get_device_queue2(DeviceCtx* dev, const VkDeviceQueueInfo2* info, VkQueue* queue);
VkResult hook_create_image_view(DeviceCtx* dev, const VkImageViewCreateInfo* create_info,
                                const VkAllocationCallbacks* allocator, VkImageView* view);
void hook_destroy_image_view(DeviceCtx* dev, VkImageView view,
                             const VkAllocationCallbacks* allocator);
void hook_cmd_bind_vertex_buffers(DeviceCtx* dev, VkCommandBuffer cmd, uint32_t first_binding,
                                  uint32_t binding_count, const VkBuffer* buffers,
                                  const VkDeviceSize* offsets);
void hook_cmd_bind_vertex_buffers2(DeviceCtx* dev, VkCommandBuffer cmd, uint32_t first_binding,
                                   uint32_t binding_count, const VkBuffer* buffers,
                                   const VkDeviceSize* offsets, const VkDeviceSize* sizes,
                                   const VkDeviceSize* strides);
void hook_cmd_bind_index_buffer(DeviceCtx* dev, VkCommandBuffer cmd, VkBuffer buffer,
                                VkDeviceSize offset, VkIndexType index_type);
void hook_cmd_draw_indirect_count(DeviceCtx* dev, VkCommandBuffer cmd, VkBuffer buffer,
                                  VkDeviceSize offset, VkBuffer count_buffer,
                                  VkDeviceSize count_buffer_offset, uint32_t max_draw_count,
                                  uint32_t stride);
void hook_cmd_draw_indexed_indirect_count(DeviceCtx* dev, VkCommandBuffer cmd, VkBuffer buffer,
                                          VkDeviceSize offset, VkBuffer count_buffer,
                                          VkDeviceSize count_buffer_offset,
                                          uint32_t max_draw_count, uint32_t stride);
VkResult hook_create_buffer(DeviceCtx* dev, const VkBufferCreateInfo* create_info,
                            const VkAllocationCallbacks* allocator, VkBuffer* buffer);
void hook_destroy_buffer(DeviceCtx* dev, VkBuffer buffer, const VkAllocationCallbacks* allocator);
VkResult hook_bind_buffer_memory(DeviceCtx* dev, VkBuffer buffer, VkDeviceMemory memory,
                                 VkDeviceSize memory_offset);
VkResult hook_map_memory(DeviceCtx* dev, VkDeviceMemory memory, VkDeviceSize offset,
                         VkDeviceSize size, VkMemoryMapFlags flags, void** data);
void hook_unmap_memory(DeviceCtx* dev, VkDeviceMemory memory);
void hook_update_descriptor_sets(DeviceCtx* dev, uint32_t descriptor_write_count,
                                 const VkWriteDescriptorSet* descriptor_writes,
                                 uint32_t descriptor_copy_count,
                                 const VkCopyDescriptorSet* descriptor_copies);
VkResult hook_allocate_memory(DeviceCtx* dev, const VkMemoryAllocateInfo* alloc_info,
                              const VkAllocationCallbacks* allocator, VkDeviceMemory* memory);
void hook_free_memory(DeviceCtx* dev, VkDeviceMemory memory, const VkAllocationCallbacks* allocator);

}  // namespace pvrmine
