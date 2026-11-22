#include "player/ptav.h"

#include <ArduinoJson.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>

namespace pt { namespace ptav {

namespace {
uint32_t rd32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
} // namespace

Parser::Parser() {}

void Parser::reset() {
    state_ = StHeader;
    hdrPos_ = 0;
    headerDone_ = false;
    chPos_ = 0;
    payloadBuf_ = nullptr;
    payloadPos_ = 0;
    skipping_ = false;
    magicPos_ = 0;
}

void Parser::feed(const uint8_t* p, size_t n) {
    size_t i = 0;
    while (i < n) {
        if (state_ == StHeader) {
            size_t need = 24 - hdrPos_;
            size_t take = std::min(need, n - i);
            std::memcpy(hdrBuf_ + hdrPos_, p + i, take);
            hdrPos_ += take;
            i += take;
            if (hdrPos_ == 24) {
                if (std::memcmp(hdrBuf_, "PTAV", 4) != 0 || hdrBuf_[4] != 1) {
                    if (onError) onError("bad", "bad header");
                    // reset header buffer to attempt resync? consume as done
                    hdrPos_ = 0;
                    // remain in StHeader; bytes already consumed
                } else {
                    header_.version = hdrBuf_[4];
                    header_.flags = hdrBuf_[5];
                    header_.width = (uint16_t)hdrBuf_[6] | ((uint16_t)hdrBuf_[7] << 8);
                    header_.height = (uint16_t)hdrBuf_[8] | ((uint16_t)hdrBuf_[9] << 8);
                    header_.fps = hdrBuf_[10];
                    header_.channels = hdrBuf_[11];
                    header_.sampleRate = rd32(hdrBuf_ + 12);
                    header_.startPositionMs = rd32(hdrBuf_ + 16);
                    header_.durationMs = rd32(hdrBuf_ + 20);
                    std::memcpy(header_.magic, "PTAV", 4);
                    if (onHeader) onHeader(header_);
                    state_ = StChunkHeader;
                    chPos_ = 0;
                }
            }
        } else if (state_ == StChunkHeader) {
            size_t need = 12 - chPos_;
            size_t take = std::min(need, n - i);
            std::memcpy(chBuf_ + chPos_, p + i, take);
            chPos_ += take;
            i += take;
            if (chPos_ == 12) {
                curType_ = static_cast<ChunkType>(chBuf_[0]);
                curPts_ = rd32(chBuf_ + 4);
                curLen_ = rd32(chBuf_ + 8);
                chPos_ = 0;
                if (curLen_ > MAX_CHUNK) {
                    if (onError) onError("toolarge", "chunk too large");
                    skipping_ = true;
                } else {
                    skipping_ = false;
                    payloadBuf_ = nullptr;
                    if (onChunkBegin) {
                        payloadBuf_ = onChunkBegin(curType_, curPts_, curLen_);
                    }
                }
                payloadPos_ = 0;
                if (curLen_ == 0) {
                    if (curType_ == ChunkType::End) {
                        // nothing
                    } else if (curType_ == ChunkType::Error) {
                        if (onError) onError("error", "");
                    }
                    if (onChunkEnd) onChunkEnd();
                    state_ = StChunkHeader;
                } else {
                    state_ = StPayload;
                }
            }
        } else if (state_ == StPayload) {
            size_t need = curLen_ - payloadPos_;
            size_t take = std::min(need, n - i);
            if (!skipping_ && payloadBuf_) {
                std::memcpy(payloadBuf_ + payloadPos_, p + i, take);
            }
            payloadPos_ += take;
            i += take;
            if (payloadPos_ >= curLen_) {
                if (!skipping_ && curType_ == ChunkType::Error && payloadBuf_) {
                    std::string json(reinterpret_cast<const char*>(payloadBuf_), curLen_);
                    // parse code/message
                    std::string code, message;
                    ArduinoJson::JsonDocument doc;
                    ArduinoJson::DeserializationError e = ArduinoJson::deserializeJson(doc, json.c_str(), json.size());
                    if (!e) {
                        code = doc["code"] | std::string();
                        message = doc["message"] | std::string();
                    }
                    if (onError) onError(code.empty() ? "error" : code, message);
                }
                if (onChunkEnd) onChunkEnd();
                payloadBuf_ = nullptr;
                state_ = StChunkHeader;
                chPos_ = 0;
            }
        }
    }
}

size_t writeHeader(uint8_t* buf, const Header& h) {
    std::memcpy(buf, "PTAV", 4);
    buf[4] = h.version;
    buf[5] = h.flags;
    buf[6] = h.width & 0xFF; buf[7] = (h.width >> 8) & 0xFF;
    buf[8] = h.height & 0xFF; buf[9] = (h.height >> 8) & 0xFF;
    buf[10] = h.fps;
    buf[11] = h.channels;
    for (int k = 0; k < 4; ++k) {
        buf[12 + k] = (h.sampleRate >> (8 * k)) & 0xFF;
        buf[16 + k] = (h.startPositionMs >> (8 * k)) & 0xFF;
        buf[20 + k] = (h.durationMs >> (8 * k)) & 0xFF;
    }
    return 24;
}

size_t writeChunkHeader(uint8_t* buf, ChunkType type, uint32_t pts, uint32_t len) {
    buf[0] = static_cast<uint8_t>(type);
    buf[1] = buf[2] = buf[3] = 0;
    for (int k = 0; k < 4; ++k) {
        buf[4 + k] = (pts >> (8 * k)) & 0xFF;
        buf[8 + k] = (len >> (8 * k)) & 0xFF;
    }
    return 12;
}

}} // namespace pt::ptav