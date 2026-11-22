#include "storage.h"
#include "core/log.h"
#include <LittleFS.h>
#include <Arduino.h>

namespace {
bool g_mounted = false;
bool g_initialized = false;

// partitions.csv names the data partition "littlefs", while LittleFS' Arduino
// wrapper defaults to "spiffs" when no label is supplied. Always pass the label.
static constexpr const char* kPartitionLabel = "littlefs";
static constexpr const char* kBasePath = "/littlefs";

bool tryMount() {
  // formatOnFail=false: when the partition label is wrong, esp_vfs_littlefs_register
  // returns ESP_ERR_NOT_FOUND (not ESP_FAIL), so the wrapper never formats. We
  // handle the format ourselves below.
  return LittleFS.begin(false, kBasePath, 4, kPartitionLabel);
}
}

namespace storage {
bool init() {
  // Idempotent: several modules (main.cpp, nav::loadStore) call init(). With a
  // failed mount they used to retry the same broken begin() on every call,
  // which produced two identical "spiffs could not be found" errors at boot.
  if (g_initialized) return g_mounted;
  g_initialized = true;

  g_mounted = tryMount();
  if (!g_mounted) {
    LOGW("LittleFS mount failed - formatting %s partition", kPartitionLabel);
    if (LittleFS.format()) {
      g_mounted = tryMount();
    } else {
      LOGE("LittleFS format failed");
    }
  }
  if (!g_mounted) {
    LOGE("LittleFS mount failed permanently (label=%s)", kPartitionLabel);
    return false;
  }
  LOGI("LittleFS mounted (%s): %u/%u bytes used", kPartitionLabel,
       (unsigned)LittleFS.usedBytes(), (unsigned)LittleFS.totalBytes());
  return true;
}
bool mounted() { return g_mounted; }

char* readFile(const std::string& path, size_t& outSize) {
  outSize = 0;
  if (!g_mounted) return nullptr;
  File f = LittleFS.open(path.c_str(), "r");
  if (!f) return nullptr;
  size_t sz = f.size();
  char* buf = (char*)ps_malloc(sz + 1);
  if (!buf) buf = (char*)malloc(sz + 1);
  if (!buf) { f.close(); return nullptr; }
  size_t rd = f.read((uint8_t*)buf, sz);
  f.close();
  buf[rd] = 0;
  outSize = rd;
  return buf;
}

bool writeFile(const std::string& path, const void* data, size_t size) {
  if (!g_mounted) return false;
  std::string tmp = path + ".tmp";
  File f = LittleFS.open(tmp.c_str(), "w");
  if (!f) return false;
  size_t w = f.write((const uint8_t*)data, size);
  f.close();
  if (w != size) { LittleFS.remove(tmp.c_str()); return false; }
  if (LittleFS.exists(path.c_str())) LittleFS.remove(path.c_str());
  bool ok = LittleFS.rename(tmp.c_str(), path.c_str());
  if (!ok) LittleFS.remove(tmp.c_str());
  return ok;
}

bool removeFile(const std::string& path) {
  if (!g_mounted) return false;
  return LittleFS.remove(path.c_str());
}
bool exists(const std::string& path) {
  if (!g_mounted) return false;
  return LittleFS.exists(path.c_str());
}
} // namespace storage
