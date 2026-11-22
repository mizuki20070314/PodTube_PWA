#include "test.h"
#include "player/ptav.h"
#include <vector>
#include <cstring>

using namespace pt::ptav;

TEST(ptav_roundtrip_header) {
    Header h; std::memcpy(h.magic,"PTAV",4); h.version=1; h.flags=3; h.width=320; h.height=180; h.fps=10; h.channels=1; h.sampleRate=22050; h.startPositionMs=1000; h.durationMs=5000;
    uint8_t buf[24];
    writeHeader(buf, h);
    // parse via Parser
    Parser p;
    bool gotHeader=false;
    p.onHeader=[&](const Header& hh){ gotHeader=true; ASSERT_EQ(hh.width, (uint16_t)320); ASSERT_EQ(hh.sampleRate, (uint32_t)22050); };
    p.feed(buf, 24);
    ASSERT_TRUE(gotHeader);
}

TEST(ptav_chunk_split) {
    // build a stream: header + one video chunk with payload "ABC"
    Header h; std::memcpy(h.magic,"PTAV",4); h.version=1; h.flags=1; h.width=320; h.height=180; h.fps=10; h.channels=1; h.sampleRate=22050; h.startPositionMs=0; h.durationMs=0;
    std::vector<uint8_t> data;
    data.resize(24); writeHeader(data.data(), h);
    uint8_t ch[12]; writeChunkHeader(ch, ChunkType::Video, 0, 3); 
    data.insert(data.end(), ch, ch+12);
    data.push_back('A'); data.push_back('B'); data.push_back('C');
    uint8_t endh[12]; writeChunkHeader(endh, ChunkType::End, 3, 0);
    data.insert(data.end(), endh, endh+12);

    // feed in random splits
    Parser p;
    std::string payload;
    p.onHeader=[](const Header&){};
    p.onChunkBegin=[&](ChunkType t, uint32_t pts, uint32_t len)->uint8_t* {
        if (t == ChunkType::Video) {
            payload.resize(len);
            return (uint8_t*)payload.data();
        }
        return nullptr;
    };
    p.onChunkEnd=[](){};
    size_t idx=0;
    // split into 1,2,3,... 
    size_t pos=0;
    size_t chunkSize=1;
    while (pos < data.size()) {
        size_t take = std::min(chunkSize, data.size()-pos);
        p.feed(data.data()+pos, take);
        pos += take;
        chunkSize = (chunkSize % 7) + 1;
    }
    ASSERT_STR_EQ(payload, "ABC");
}

TEST(ptav_max_chunk) {
    // header
    Header h; std::memcpy(h.magic,"PTAV",4); h.version=1; h.flags=1; h.width=1; h.height=1; h.fps=1; h.channels=1; h.sampleRate=8000; h.startPositionMs=0; h.durationMs=0;
    std::vector<uint8_t> data; data.resize(24); writeHeader(data.data(), h);
    uint8_t ch[12]; writeChunkHeader(ch, ChunkType::Video, 0, 256*1024+1); data.insert(data.end(), ch, ch+12);
    Parser p;
    bool errored=false;
    p.onHeader=[](const Header&){};
    p.onError=[&](const std::string&, const std::string&){ errored=true; };
    p.feed(data.data(), data.size());
    ASSERT_TRUE(errored);
}