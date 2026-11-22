// Host helper for make_jpeg_selftest.py. Decodes a 320x180 baseline JPEG with the firmware's
// JPEGDEC built as the scalar decoder (-DNO_SIMD) and writes the picture to stdout as RGB565 in
// native (little-endian) byte order, row by row. The call order is the one of player.cpp
// decodeFrame(): openRAM, setPixelType, decode; the blocks are placed with putJpegBlock().
//
//   jpeg_ref_dump <file.jpg>  > picture.rgb565
#include "JPEGDEC.h"
#include "player/player_core.h"
#include <cstdint>
#include <cstdio>
#include <memory>
#include <vector>

namespace {

constexpr int kW = 320;
constexpr int kH = 180;
std::vector<uint16_t> g_pic(kW * kH, 0);

int drawBlock(JPEGDRAW* d) {
    pt::playercore::putJpegBlock(d->x, d->y, d->iWidth, d->iHeight, d->iWidthUsed, d->pPixels,
        [](int x, int y, int w, int h, const uint16_t* src) {
            for (int r = 0; r < h; ++r) {
                for (int c = 0; c < w; ++c) {
                    const int dx = x + c, dy = y + r;
                    if (dx < 0 || dy < 0 || dx >= kW || dy >= kH) continue;
                    g_pic[dy * kW + dx] = src[r * w + c];
                }
            }
        });
    return 1;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: jpeg_ref_dump <file.jpg>\n");
        return 1;
    }
    std::FILE* f = std::fopen(argv[1], "rb");
    if (!f) { std::fprintf(stderr, "cannot open %s\n", argv[1]); return 1; }
    std::fseek(f, 0, SEEK_END);
    const long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    std::vector<uint8_t> data((size_t)n);
    const size_t got = std::fread(data.data(), 1, data.size(), f);
    std::fclose(f);
    if (got != data.size()) { std::fprintf(stderr, "short read\n"); return 1; }

    std::unique_ptr<JPEGDEC> dec(new JPEGDEC());
    if (!dec->openRAM(data.data(), (int)data.size(), drawBlock)) { std::fprintf(stderr, "openRAM failed\n"); return 2; }
    dec->setPixelType(RGB565_LITTLE_ENDIAN);
    if (dec->getWidth() != kW || dec->getHeight() != kH) {
        std::fprintf(stderr, "expected %dx%d, got %dx%d\n", kW, kH, dec->getWidth(), dec->getHeight());
        return 3;
    }
    if (!dec->decode(0, 0, 0)) { std::fprintf(stderr, "decode failed\n"); return 4; }
    dec->close();
    std::fwrite(g_pic.data(), sizeof(uint16_t), g_pic.size(), stdout);
    return 0;
}
