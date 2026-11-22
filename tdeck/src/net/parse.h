#pragma once
#include <cstddef>
#include <string>
#include "net/models.h"
#include <ArduinoJson.h>

namespace pt { namespace net {

bool parseFeedPage(const char* json, size_t len, FeedPage& out, ApiError* err = nullptr,
                   ArduinoJson::Allocator* alloc = nullptr, std::string* visitor = nullptr);

bool parseWatchInfo(const char* json, size_t len, WatchInfo& out, ApiError* err = nullptr,
                    ArduinoJson::Allocator* alloc = nullptr, std::string* visitor = nullptr);

bool parsePlayInfo(const char* json, size_t len, PlayInfo& out, ApiError* err = nullptr,
                   ArduinoJson::Allocator* alloc = nullptr, std::string* visitor = nullptr);

// api.cgi/captions: {"cues":[[startSec, endSec, "text"], ...]}. Malformed entries are skipped and
// the cues come out sorted by start (at most kMaxCaptionCues). False when the body has no cues array.
constexpr size_t kMaxCaptionCues = 8000;
bool parseCaptionCues(const char* json, size_t len, CaptionList& out, ApiError* err = nullptr,
                      ArduinoJson::Allocator* alloc = nullptr, std::string* visitor = nullptr);

bool parseCommentsPage(const char* json, size_t len, CommentsPage& out, ApiError* err = nullptr,
                       ArduinoJson::Allocator* alloc = nullptr, std::string* visitor = nullptr);

bool parseChannelInfo(const char* json, size_t len, ChannelInfo& out, ApiError* err = nullptr,
                      ArduinoJson::Allocator* alloc = nullptr, std::string* visitor = nullptr);

bool parsePlaylistInfo(const char* json, size_t len, PlaylistInfo& out, ApiError* err = nullptr,
                       ArduinoJson::Allocator* alloc = nullptr, std::string* visitor = nullptr);

bool parseSuggestions(const char* json, size_t len, Suggestions& out, ApiError* err = nullptr,
                      ArduinoJson::Allocator* alloc = nullptr, std::string* visitor = nullptr);

bool parseDeviceCode(const char* json, size_t len, DeviceCode& out, ApiError* err = nullptr,
                     ArduinoJson::Allocator* alloc = nullptr, std::string* visitor = nullptr);

bool parseTokens(const char* json, size_t len, Tokens& out, ApiError* err = nullptr,
                 ArduinoJson::Allocator* alloc = nullptr, std::string* visitor = nullptr);

// Parse an error response body {"error":{"code","message","status"}}.
bool parseApiError(const char* json, size_t len, ApiError& out, ArduinoJson::Allocator* alloc = nullptr);

}} // namespace pt::net