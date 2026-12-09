#include "proxy/proxy_real.h"

#include "common/log.h"

#include <dlfcn.h>

#include <mutex>
#include <string>
#include <vector>

namespace pvrmine {
namespace {

struct RealState {
  void* handle = nullptr;
  std::string path;
  PFN_vkGetInstanceProcAddr gipa = nullptr;
  void* (*icd_gipa)(VkInstance, const char*) = nullptr;
  void* (*icd_gpdpa)(VkInstance, const char*) = nullptr;
  bool icd = false;
};

// Function-local so the state is initialized on first use, never by a
// constructor that might run before C++ static initializers.
RealState& state() {
  static RealState s;
  return s;
}

std::string self_path() {
  Dl_info info{};
  if (dladdr(reinterpret_cast<void*>(&ensure_real_loaded), &info) && info.dli_fname) {
    return info.dli_fname;
  }
  return {};
}

std::string dir_name(const std::string& path) {
  const size_t slash = path.find_last_of('/');
  if (slash == std::string::npos) return ".";
  return path.substr(0, slash);
}

// Returns true when `fn` lives in this proxy itself. Loading ourselves as the
// "real" library would recurse forever, which is possible if the user copies
// libvulkan_pvrmine.so over libvulkan_real.so by mistake.
bool is_self_symbol(void* fn) {
  if (!fn) return false;
  Dl_info self{};
  Dl_info target{};
  if (!dladdr(reinterpret_cast<void*>(&ensure_real_loaded), &self) || !self.dli_fbase) {
    return false;
  }
  if (!dladdr(fn, &target)) return false;
  return target.dli_fbase == self.dli_fbase;
}

void load_once() {
  RealState& real = state();
  const char* env = get_env("PVRMINE_REAL_VULKAN");
  const std::string self = self_path();
  const std::string dir = dir_name(self);

  std::vector<std::string> candidates;
  if (env && *env) candidates.emplace_back(env);
  if (!dir.empty()) {
    candidates.push_back(dir + "/libvulkan_real.so");
    candidates.push_back(dir + "/libvulkan.so.original");
    candidates.push_back(dir + "/libvulkan.so.real");
  }
  candidates.emplace_back("libvulkan_real.so");
  candidates.emplace_back("/system/lib64/libvulkan.so");
  candidates.emplace_back("/system/lib/libvulkan.so");
  candidates.emplace_back("libvulkan.so.1");

  for (const auto& candidate : candidates) {
    if (!self.empty() && candidate == self) continue;
    void* handle = dlopen(candidate.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!handle) continue;

    auto gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(handle, "vkGetInstanceProcAddr"));
    auto icd_gipa = reinterpret_cast<void* (*)(VkInstance, const char*)>(
        dlsym(handle, "vk_icdGetInstanceProcAddr"));
    auto icd_gpdpa = reinterpret_cast<void* (*)(VkInstance, const char*)>(
        dlsym(handle, "vk_icdGetPhysicalDeviceProcAddr"));

    if (!gipa && !icd_gipa) {
      dlclose(handle);
      continue;
    }
    if (is_self_symbol(reinterpret_cast<void*>(gipa)) ||
        is_self_symbol(reinterpret_cast<void*>(icd_gipa))) {
      dlclose(handle);
      log_line('W', "ignoring %s: it resolves to this proxy itself", candidate.c_str());
      continue;
    }

    real.handle = handle;
    real.path = candidate;
    real.gipa = gipa;
    real.icd_gipa = icd_gipa;
    real.icd_gpdpa = icd_gpdpa;
    real.icd = (gipa == nullptr && icd_gipa != nullptr);

    log_init(real.icd ? "proxy-icd" : "proxy-loader");
    log_line('I', "real Vulkan: path=%s mode=%s gipa=%p icd_gipa=%p", candidate.c_str(),
             real.icd ? "icd" : "loader", reinterpret_cast<void*>(gipa),
             reinterpret_cast<void*>(icd_gipa));
    return;
  }

  log_init("proxy-missing-real");
  log_line('E', "no real Vulkan library found; set PVRMINE_REAL_VULKAN to the container's "
                "original libvulkan.so");
}

}  // namespace

void ensure_real_loaded() {
  static std::once_flag once;
  std::call_once(once, load_once);
}

bool real_ready() {
  ensure_real_loaded();
  return state().handle != nullptr;
}

bool real_is_icd() {
  ensure_real_loaded();
  return state().icd;
}

const char* real_path() {
  ensure_real_loaded();
  return state().path.c_str();
}

PFN_vkGetInstanceProcAddr real_gipa() {
  ensure_real_loaded();
  const RealState& real = state();
  if (real.gipa) return real.gipa;
  // ICD mode: the ICD entry point has the same calling convention.
  return reinterpret_cast<PFN_vkGetInstanceProcAddr>(real.icd_gipa);
}

void* real_symbol(const char* name) {
  ensure_real_loaded();
  const RealState& real = state();
  if (!real.handle || !name) return nullptr;
  return dlsym(real.handle, name);
}

void* real_icd_gpdpa(VkInstance instance, const char* name) {
  ensure_real_loaded();
  const RealState& real = state();
  if (!real.icd_gpdpa) return nullptr;
  return real.icd_gpdpa(instance, name);
}

}  // namespace pvrmine
