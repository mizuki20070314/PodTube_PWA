#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace pt { namespace ptav {

struct Header {
    char magic[4]; // "PTAV"
    uint8_t version;
    uint8_t flags; // bit0 video, bit1 audio
    uint16_t width;
    uint16_t height;
    uint8_t fps;
    uint8_t channels;
    uint32_t sampleRate;
    uint32_t startPositionMs;
    uint32_t durationMs;
};

enum class ChunkType : uint8_t { Video = 'V', Audio = 'A', AudioAdpcm = 'P', End = 'E', Error = 'X' };

struct ChunkInfo {
    ChunkType type;
    uint32_t pts;
    uint32_t len;
    // for Error chunks, payload is JSON
};

class Parser {
public:
    // Callbacks
    std::function<void(const Header&)> onHeader;
    // Called when a chunk payload is about to be delivered; return a buffer of
    // `len` bytes to receive the payload, or nullptr to skip. For E/X with
    // payload, len may be 0 (E) or >0 (X).
    std::function<uint8_t*(ChunkType type, uint32_t pts, uint32_t len)> onChunkBegin;
    std::function<void()> onChunkEnd;
    std::function<void(const std::string& code, const std::string& message)> onError;

    static constexpr uint32_t MAX_CHUNK = 256 * 1024;

    Parser();
    // Feed bytes; handles arbitrary splits.
    void feed(const uint8_t* p, size_t n);
    void reset();

private:
    enum State { StMagic, StHeader, StChunkHeader, StPayload };
    State state_ = StHeader;
    // header accumulation
    uint8_t hdrBuf_[24];
    size_t hdrPos_ = 0;
    Header header_{};
    bool headerDone_ = false;
    // chunk header
    uint8_t chBuf_[12];
    size_t chPos_ = 0;
    ChunkType curType_ = ChunkType::End;
    uint32_t curPts_ = 0;
    uint32_t curLen_ = 0;
    uint8_t* payloadBuf_ = nullptr;
    size_t payloadPos_ = 0;
    bool skipping_ = false;
    // magic accumulation
    size_t magicPos_ = 0;
};

// Writer helpers
size_t writeHeader(uint8_t* buf, const Header& h); // returns 24
size_t writeChunkHeader(uint8_t* buf, ChunkType type, uint32_t pts, uint32_t len); // returns 12

}} // namespace pt::ptav