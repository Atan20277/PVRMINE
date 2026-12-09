#pragma once

#include "vulkan/vulkan.h"

#include <string>

namespace pvrmine {

std::string format_name(VkFormat format);
std::string image_type_name(VkImageType type);
std::string tiling_name(VkImageTiling tiling);
std::string sharing_mode_name(VkSharingMode mode);
std::string sample_count_name(VkSampleCountFlagBits samples);
std::string color_space_name(VkColorSpaceKHR space);
std::string present_mode_name(VkPresentModeKHR mode);

// already-encoded JSON array of usage names
std::string image_usage_array(VkImageUsageFlags usage);
// already-encoded JSON array of image create flag names
std::string image_create_flags_array(VkImageCreateFlags flags);
// already-encoded JSON array of queue flag names
std::string queue_flags_array(VkQueueFlags flags);
// already-encoded JSON array of memory property names
std::string memory_property_array(VkMemoryPropertyFlags flags);
// already-encoded JSON array of heap flag names
std::string memory_heap_flags_array(VkMemoryHeapFlags flags);

}  // namespace pvrmine
