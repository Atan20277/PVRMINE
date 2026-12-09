// End-to-end smoke test for the proxy: dlopen libvulkan_pvrmine.so against the
// fake Vulkan implementation, then verify that every hooked call is forwarded
// exactly once and that the proxy writes its injection marker.
//
// Usage: proxy_smoke <libvulkan_pvrmine.so> <libvulkan_fake.so> [disabled]
//
// The "disabled" mode sets PVRMINE_DISABLE=1 and checks that behaviour is still
// pass-through while no logs or markers are produced.

#include "vulkan/vulkan.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <dlfcn.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include "fake_counters.h"

namespace {

int g_failures = 0;

void check(bool condition, const char* what) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", what);
  ++g_failures;
}

uint64_t fake_count(int which) {
  using Fn = uint64_t (*)(int);
  static Fn fn = nullptr;
  if (!fn) fn = reinterpret_cast<Fn>(dlsym(RTLD_DEFAULT, "pvrmine_fake_count"));
  return fn ? fn(which) : 0;
}

std::vector<uint32_t> minimal_spirv() {
  std::vector<uint32_t> words;
  words.push_back(0x07230203);  // magic
  words.push_back(0x00010000);  // version 1.0
  words.push_back(0);           // generator
  words.push_back(2);           // bound
  words.push_back(0);           // schema
  words.push_back((2u << 16) | 17u);  // OpCapability
  words.push_back(1u);                // Shader
  words.push_back((5u << 16) | 15u);  // OpEntryPoint Fragment id=1 "main"
  words.push_back(4u);
  words.push_back(1u);
  words.push_back(static_cast<uint32_t>('m') | (static_cast<uint32_t>('a') << 8) |
                  (static_cast<uint32_t>('i') << 16) | (static_cast<uint32_t>('n') << 24));
  words.push_back(0u);
  return words;
}

bool file_exists(const std::string& path) { return ::access(path.c_str(), F_OK) == 0; }

void clear_dir(const std::string& dir) {
  DIR* d = ::opendir(dir.c_str());
  if (!d) return;
  while (dirent* entry = ::readdir(d)) {
    const std::string name = entry->d_name;
    if (name == "." || name == "..") continue;
    ::unlink((dir + "/" + name).c_str());
  }
  ::closedir(d);
}

bool baseline_is_valid(const std::string& dir) {  DIR* d = ::opendir(dir.c_str());
  if (!d) return false;
  bool found = false;
  while (dirent* entry = ::readdir(d)) {
    const std::string name = entry->d_name;
    if (name.rfind("pvrmine-baseline-", 0) != 0) continue;
    FILE* f = std::fopen((dir + "/" + name).c_str(), "rb");
    if (!f) continue;
    std::string text;
    char buf[4096];
    size_t n = 0;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) text.append(buf, n);
    std::fclose(f);
    if (text.find("\"kind\":\"baseline\"") != std::string::npos &&
        text.find("\"device\":{\"deviceName\"") != std::string::npos &&
        text.find("\"formatSupport\":[") != std::string::npos) {
      found = true;
    }
  }
  ::closedir(d);
  return found;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 3) {
    std::fprintf(stderr, "usage: %s <proxy.so> <fake.so> [disabled]\n", argv[0]);
    return 2;
  }
  const std::string proxy_path = argv[1];
  const std::string fake_path = argv[2];
  const bool disabled = argc > 3 && std::strcmp(argv[3], "disabled") == 0;
  const std::string log_dir = disabled ? "pvrmine-proxy-test-disabled"
                                       : "pvrmine-proxy-test-normal";

  ::mkdir(log_dir.c_str(), 0700);
  clear_dir(log_dir);
  const std::string marker = log_dir + "/pvrmine-loaded.txt";
  ::unlink(marker.c_str());

  ::setenv("PVRMINE_REAL_VULKAN", fake_path.c_str(), 1);
  ::setenv("PVRMINE_LOG_DIR", log_dir.c_str(), 1);
  ::setenv("PVRMINE_DISABLE", disabled ? "1" : "0", 1);

  // Load the fake into the global scope first so the test can read its
  // counters through dlsym(RTLD_DEFAULT). The proxy's own dlopen() then finds
  // the already-loaded library.
  void* fake_handle = ::dlopen(fake_path.c_str(), RTLD_NOW | RTLD_GLOBAL);
  if (!fake_handle) {
    std::fprintf(stderr, "FAIL: dlopen(%s): %s\n", fake_path.c_str(), ::dlerror());
    return 1;
  }

  void* handle = ::dlopen(proxy_path.c_str(), RTLD_NOW | RTLD_LOCAL);
  if (!handle) {
    std::fprintf(stderr, "FAIL: dlopen(%s): %s\n", proxy_path.c_str(), ::dlerror());
    return 1;
  }

  auto gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(
      ::dlsym(handle, "vkGetInstanceProcAddr"));
  check(gipa != nullptr, "proxy exports vkGetInstanceProcAddr");
  if (!gipa) return 1;

  auto enumerate_version = reinterpret_cast<PFN_vkEnumerateInstanceVersion>(
      ::dlsym(handle, "vkEnumerateInstanceVersion"));
  check(enumerate_version != nullptr, "proxy exports vkEnumerateInstanceVersion");
  uint32_t version = 0;
  if (enumerate_version && enumerate_version(&version) == VK_SUCCESS) {
    check(version == VK_API_VERSION_1_0, "forwarded vkEnumerateInstanceVersion");
    check(fake_count(FAKE_ENUM_VERSION) == 1, "fake saw vkEnumerateInstanceVersion");
  }

  check(file_exists(marker) != disabled, "injection marker matches disable mode");

  auto create_instance = reinterpret_cast<PFN_vkCreateInstance>(
      ::dlsym(handle, "vkCreateInstance"));
  check(create_instance != nullptr, "proxy exports vkCreateInstance");

  VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
  app.pApplicationName = "pvrmine-smoke";
  app.apiVersion = VK_API_VERSION_1_0;
  VkInstanceCreateInfo instance_ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
  instance_ci.pApplicationInfo = &app;
  VkInstance instance = VK_NULL_HANDLE;
  check(create_instance && create_instance(&instance_ci, nullptr, &instance) == VK_SUCCESS,
        "vkCreateInstance succeeds");
  check(instance != VK_NULL_HANDLE, "vkCreateInstance returns a handle");
  check(fake_count(FAKE_CREATE_INSTANCE) == 1, "fake saw vkCreateInstance");

  auto create_device =
      reinterpret_cast<PFN_vkCreateDevice>(gipa(instance, "vkCreateDevice"));
  check(create_device != nullptr, "GIPA returns vkCreateDevice");

  VkDeviceCreateInfo device_ci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
  VkDevice device = VK_NULL_HANDLE;
  const VkPhysicalDevice physical = reinterpret_cast<VkPhysicalDevice>(static_cast<uintptr_t>(0x9000));
  check(create_device && create_device(physical, &device_ci, nullptr, &device) == VK_SUCCESS,
        "vkCreateDevice succeeds");
  check(device != VK_NULL_HANDLE, "vkCreateDevice returns a handle");
  check(fake_count(FAKE_CREATE_DEVICE) == 1, "fake saw vkCreateDevice");
  check(baseline_is_valid(log_dir) == !disabled, "baseline JSON matches disable mode");

  auto gdpa = reinterpret_cast<PFN_vkGetDeviceProcAddr>(
      gipa(instance, "vkGetDeviceProcAddr"));
  check(gdpa != nullptr, "GIPA returns vkGetDeviceProcAddr");

  auto create_image = reinterpret_cast<PFN_vkCreateImage>(gdpa(device, "vkCreateImage"));
  check(create_image != nullptr, "GDPA returns vkCreateImage");
  VkImageCreateInfo image_ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  image_ci.imageType = VK_IMAGE_TYPE_2D;
  image_ci.format = VK_FORMAT_B8G8R8A8_UNORM;
  image_ci.extent = {1920, 1080, 1};
  image_ci.mipLevels = 1;
  image_ci.arrayLayers = 1;
  image_ci.samples = VK_SAMPLE_COUNT_1_BIT;
  image_ci.tiling = VK_IMAGE_TILING_OPTIMAL;
  image_ci.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
  image_ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
  image_ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  VkImage image = VK_NULL_HANDLE;
  check(create_image && create_image(device, &image_ci, nullptr, &image) == VK_SUCCESS,
        "vkCreateImage succeeds");
  check(fake_count(FAKE_CREATE_IMAGE) == 1, "fake saw vkCreateImage");

  auto create_shader =
      reinterpret_cast<PFN_vkCreateShaderModule>(gdpa(device, "vkCreateShaderModule"));
  check(create_shader != nullptr, "GDPA returns vkCreateShaderModule");
  std::vector<uint32_t> spirv = minimal_spirv();
  VkShaderModuleCreateInfo shader_ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
  shader_ci.codeSize = spirv.size() * sizeof(uint32_t);
  shader_ci.pCode = spirv.data();
  VkShaderModule shader = VK_NULL_HANDLE;
  check(create_shader && create_shader(device, &shader_ci, nullptr, &shader) == VK_SUCCESS,
        "vkCreateShaderModule succeeds");
  check(fake_count(FAKE_CREATE_SHADER) == 1, "fake saw vkCreateShaderModule");

  auto allocate = reinterpret_cast<PFN_vkAllocateMemory>(gdpa(device, "vkAllocateMemory"));
  check(allocate != nullptr, "GDPA returns vkAllocateMemory");
  VkMemoryAllocateInfo alloc_ci{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
  alloc_ci.allocationSize = 64 * 1024 * 1024;
  alloc_ci.memoryTypeIndex = 0;
  VkDeviceMemory memory = VK_NULL_HANDLE;
  check(allocate && allocate(device, &alloc_ci, nullptr, &memory) == VK_SUCCESS,
        "vkAllocateMemory succeeds");
  check(fake_count(FAKE_ALLOCATE_MEMORY) == 1, "fake saw vkAllocateMemory");

  auto barrier = reinterpret_cast<PFN_vkCmdPipelineBarrier>(
      gdpa(device, "vkCmdPipelineBarrier"));
  check(barrier != nullptr, "GDPA returns vkCmdPipelineBarrier");
  VkImageMemoryBarrier image_barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
  image_barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
  image_barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
  image_barrier.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  image_barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  image_barrier.image = image;
  image_barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  const VkCommandBuffer cmd = reinterpret_cast<VkCommandBuffer>(static_cast<uintptr_t>(0x7000));
  if (barrier) {
    barrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1,
            &image_barrier);
  }
  check(fake_count(FAKE_BARRIER) == 1, "fake saw vkCmdPipelineBarrier");

  auto barrier2 = reinterpret_cast<PFN_vkCmdPipelineBarrier2>(
      gdpa(device, "vkCmdPipelineBarrier2"));
  check(barrier2 != nullptr, "GDPA returns vkCmdPipelineBarrier2");
  VkImageMemoryBarrier2 image_barrier2{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
  image_barrier2.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  image_barrier2.dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
  image_barrier2.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
  image_barrier2.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
  image_barrier2.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  image_barrier2.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  image_barrier2.image = image;
  image_barrier2.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
  dependency.imageMemoryBarrierCount = 1;
  dependency.pImageMemoryBarriers = &image_barrier2;
  if (barrier2) barrier2(cmd, &dependency);
  check(fake_count(FAKE_BARRIER2) == 1, "fake saw vkCmdPipelineBarrier2");

  auto submit = reinterpret_cast<PFN_vkQueueSubmit>(gdpa(device, "vkQueueSubmit"));
  check(submit != nullptr, "GDPA returns vkQueueSubmit");
  const VkQueue queue = reinterpret_cast<VkQueue>(static_cast<uintptr_t>(0x8000));
  VkSubmitInfo submit_info{VK_STRUCTURE_TYPE_SUBMIT_INFO};
  if (submit) submit(queue, 1, &submit_info, VK_NULL_HANDLE);
  check(fake_count(FAKE_SUBMIT) == 1, "fake saw vkQueueSubmit");

  auto submit2 = reinterpret_cast<PFN_vkQueueSubmit2>(gdpa(device, "vkQueueSubmit2"));
  check(submit2 != nullptr, "GDPA returns vkQueueSubmit2");
  VkSubmitInfo2 submit_info2{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
  if (submit2) submit2(queue, 1, &submit_info2, VK_NULL_HANDLE);
  check(fake_count(FAKE_SUBMIT2) == 1, "fake saw vkQueueSubmit2");

  auto present = reinterpret_cast<PFN_vkQueuePresentKHR>(gdpa(device, "vkQueuePresentKHR"));
  check(present != nullptr, "GDPA returns vkQueuePresentKHR");
  VkPresentInfoKHR present_info{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
  if (present) present(queue, &present_info);
  check(fake_count(FAKE_PRESENT) == 1, "fake saw vkQueuePresentKHR");

  auto create_swapchain =
      reinterpret_cast<PFN_vkCreateSwapchainKHR>(gdpa(device, "vkCreateSwapchainKHR"));
  check(create_swapchain != nullptr, "GDPA returns vkCreateSwapchainKHR");
  VkSwapchainCreateInfoKHR swapchain_ci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
  swapchain_ci.surface = reinterpret_cast<VkSurfaceKHR>(static_cast<uintptr_t>(0x9001));
  swapchain_ci.minImageCount = 2;
  swapchain_ci.imageFormat = VK_FORMAT_B8G8R8A8_UNORM;
  swapchain_ci.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
  swapchain_ci.imageExtent = {1920, 1080};
  swapchain_ci.imageArrayLayers = 1;
  swapchain_ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
  swapchain_ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
  swapchain_ci.preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
  swapchain_ci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
  swapchain_ci.presentMode = VK_PRESENT_MODE_FIFO_KHR;
  swapchain_ci.clipped = VK_TRUE;
  VkSwapchainKHR swapchain = VK_NULL_HANDLE;
  check(create_swapchain &&
            create_swapchain(device, &swapchain_ci, nullptr, &swapchain) == VK_SUCCESS,
        "vkCreateSwapchainKHR succeeds");
  check(fake_count(FAKE_SWAPCHAIN) == 1, "fake saw vkCreateSwapchainKHR");

  if (g_failures) {
    std::fprintf(stderr, "%d proxy smoke check(s) failed (mode=%s)\n", g_failures,
                 disabled ? "disabled" : "normal");
    return 1;
  }
  std::printf("proxy smoke test passed (mode=%s)\n", disabled ? "disabled" : "normal");
  return 0;
}
