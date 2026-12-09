#include "common/log.h"

#include "common/json.h"

#include <cerrno>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>

#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#ifndef PVRMINE_VERSION
#define PVRMINE_VERSION "0.0.0"
#endif

#ifdef PVRMINE_ANDROID
#include <android/log.h>
#include <sys/syscall.h>
#endif

namespace pvrmine {
namespace {

std::once_flag g_init_once;
std::mutex g_file_mutex;
FILE* g_file = nullptr;
std::string g_dir;
bool g_disabled = false;

std::string default_dir() {
  if (const char* env = std::getenv("PVRMINE_LOG_DIR"); env && *env) {
    return env;
  }
  if (const char* home = std::getenv("HOME"); home && *home) {
    return std::string(home) + "/pvrmine";
  }
  return {};
}

void init_impl() {
  const char* disable = std::getenv("PVRMINE_DISABLE");
  g_disabled = disable && std::strcmp(disable, "1") == 0;
  if (g_disabled) return;

  g_dir = default_dir();
  if (g_dir.empty()) return;
  if (!ensure_dir(g_dir)) return;

  const std::string path =
      g_dir + "/pvrmine-" + std::to_string(process_id()) + ".jsonl";
  g_file = std::fopen(path.c_str(), "a");
}

}  // namespace

bool log_enabled() {
  std::call_once(g_init_once, init_impl);
  return !g_disabled;
}

void log_init(const char* component) {
  std::call_once(g_init_once, init_impl);
  if (!log_enabled()) return;
  std::string fields = "\"component\":" + json_string(component ? component : "unknown");
  fields += ",\"version\":" + json_string(PVRMINE_VERSION);
  log_event("meta", "loaded", fields);
  log_line('I', "PVRMINE loaded component=%s version=%s dir=%s",
           component ? component : "unknown", PVRMINE_VERSION,
           g_dir.empty() ? "(logcat only)" : g_dir.c_str());
  const char* real = get_env("PVRMINE_REAL_VULKAN");
  if (!g_dir.empty()) {
    const std::string marker = g_dir + "/pvrmine-loaded.txt";
    std::string text = "component=";
    text += component ? component : "unknown";
    text += "\nversion=" PVRMINE_VERSION "\npid=" + std::to_string(process_id());
    text += "\nmode=";
    text += (component && std::strstr(component, "proxy")) ? "proxy" : "layer";
    if (real && *real) {
      text += "\nreal_vulkan=";
      text += real;
    }
    text += "\n";
    write_file(marker, text.data(), text.size());
  }
}

void log_line(char level, const char* fmt, ...) {
  // PVRMINE_DISABLE=1 must be indistinguishable from not being loaded, so no
  // banner is printed either.
  if (!log_enabled()) return;

  char message[2048];
  va_list args;
  va_start(args, fmt);
  std::vsnprintf(message, sizeof(message), fmt, args);
  va_end(args);

#ifdef PVRMINE_ANDROID
  int priority = ANDROID_LOG_INFO;
  if (level == 'W') priority = ANDROID_LOG_WARN;
  if (level == 'E') priority = ANDROID_LOG_ERROR;
  if (level == 'D') priority = ANDROID_LOG_DEBUG;
  __android_log_print(priority, "PVRMINE", "%s", message);
#else
  std::fprintf(stderr, "[PVRMINE %c] %s\n", level, message);
#endif
}

void log_event(const char* category, const char* event, const std::string& fields) {
  if (!log_enabled()) return;
  std::string line = "{\"ts\":" + json_u64(now_ms());
  line += ",\"pid\":" + json_u32(static_cast<uint32_t>(process_id()));
  line += ",\"tid\":" + json_u32(static_cast<uint32_t>(thread_id()));
  line += ",\"cat\":" + json_string(category ? category : "");
  line += ",\"event\":" + json_string(event ? event : "");
  if (!fields.empty()) {
    line += ',';
    line += fields;
  }
  line += "}\n";

  std::lock_guard<std::mutex> lock(g_file_mutex);
  if (g_file) {
    std::fwrite(line.data(), 1, line.size(), g_file);
    std::fflush(g_file);
  }
}

void log_flush() {
  std::lock_guard<std::mutex> lock(g_file_mutex);
  if (g_file) std::fflush(g_file);
}

const char* get_env(const char* name) { return std::getenv(name); }

bool env_flag(const char* name, bool fallback) {
  const char* value = std::getenv(name);
  if (!value || !*value) return fallback;
  return std::strcmp(value, "0") != 0 && std::strcmp(value, "false") != 0;
}

std::string log_dir() {
  std::call_once(g_init_once, init_impl);
  return g_dir;
}

bool ensure_dir(const std::string& path) {
  if (path.empty()) return false;
  if (::mkdir(path.c_str(), 0700) == 0) return true;
  return errno == EEXIST;
}

bool write_file(const std::string& path, const void* data, size_t size) {
  FILE* f = std::fopen(path.c_str(), "wb");
  if (!f) return false;
  const bool ok = std::fwrite(data, 1, size, f) == size;
  std::fclose(f);
  return ok;
}

uint64_t now_ms() {
  using namespace std::chrono;
  return static_cast<uint64_t>(
      duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count());
}

int process_id() { return static_cast<int>(::getpid()); }

int thread_id() {
#ifdef PVRMINE_ANDROID
  return static_cast<int>(::syscall(SYS_gettid));
#else
  return static_cast<int>(std::hash<std::thread::id>{}(std::this_thread::get_id()));
#endif
}

}  // namespace pvrmine
