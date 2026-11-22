#pragma once
#ifdef ARDUINO
#include <Arduino.h>
#include <string>
#include <functional>
#include <cstdint>

namespace net { namespace thumbs {

void init();

// Returns a request id. The callback receives pixels (PSRAM, RGB565) or nullptr on failure.
//   cover=false: the whole image is box-scaled to w x h (aspect ratio not kept).
//   cover=true:  the largest centred crop with the w:h aspect ratio is scaled to w x h
//                (portrait cards from landscape or portrait sources).
// A failed fetch or decode is retried by the worker a few times, with backoff, while a
// live request for the image exists; the callback gets nullptr only after the last try.
// The pixels belong to the cache. They are valid during the callback, and afterwards
// only while pinned (pin()/unpin()): the cache may evict an unpinned image at any time.
uint32_t request(const std::string& url, int w, int h,
                 std::function<void(uint32_t, uint16_t*, int, int)> cb, bool cover = false);

// Cancel one request: its callback is not called. When no other live request waits
// for the same image, its queued job is dropped as well.
void cancel(uint32_t id);
void cancelAll();
// True while request `id` still has a live callback (queued, fetching or waiting to retry).
bool isPending(uint32_t id);
// Keep cached pixels from being evicted while a list row shows them. Calls nest.
void pin(const uint16_t* px);
void unpin(const uint16_t* px);
// Refresh the LRU timestamp for an already-cached thumb without re-posting a
// callback (used while a visible row keeps referencing its pixels).
void touch(const std::string& url, int w, int h, bool cover = false);

// Cache budget (bytes). Default ~1.5 MB. A soft limit: pinned images are never evicted.
void setBudget(size_t bytes);
size_t budget();

}} // namespace net::thumbs
#endif
