#pragma once
#include <Arduino.h>
#include <stddef.h>
#include <string>

namespace storage {
bool init(); // mount LittleFS
bool mounted();
// Read whole file into a PSRAM-allocated buffer. Caller frees with free().
// Returns nullptr on failure; sets outSize.
char* readFile(const std::string& path, size_t& outSize);
// Atomic write: write to tmp then rename.
bool writeFile(const std::string& path, const void* data, size_t size);
bool removeFile(const std::string& path);
bool exists(const std::string& path);
}