#pragma once

#include <cstdint>
#include <cstddef>
#include <string>

namespace pvrmine {

// Returns false when PVRMINE_DISABLE=1.
bool log_enabled();

// Lazily creates the log directory/file and writes a meta banner for the
// component that loaded this copy of the library.
void log_init(const char* component);

// logcat (Android) or stderr (host).
void log_line(char level, const char* fmt, ...) __attribute__((format(printf, 2, 3)));

// Writes one JSON object line. `fields` must be a comma-separated list of
// already-encoded "key":value pairs, or an empty string.
void log_event(const char* category, const char* event, const std::string& fields);

void log_flush();

const char* get_env(const char* name);
bool env_flag(const char* name, bool fallback);

std::string log_dir();
bool ensure_dir(const std::string& path);
bool write_file(const std::string& path, const void* data, size_t size);

uint64_t now_ms();
int process_id();
int thread_id();

}  // namespace pvrmine
