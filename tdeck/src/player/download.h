#pragma once
#ifdef ARDUINO
#include <Arduino.h>
#include <string>
#include <vector>
#include <functional>
#include "net/models.h"

namespace player { namespace download {

struct Item {
    std::string videoId, title, author, path;
    float duration = 0;
};

void init();
// Start download; returns request id (0 on failure to start).
uint32_t start(const std::string& videoId, const pt::net::PlayInfo& info,
               std::function<void(int)> progressCb,
               std::function<void(bool, const std::string&)> doneCb);
void cancel(uint32_t id);
bool isDownloading();
std::vector<Item> list();
bool removeItem(const std::string& videoId);

} } // namespace
#endif