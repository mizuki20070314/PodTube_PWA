// Video frame decode check. The JPEGs in test/native/fixtures/video are synthetic pictures:
// smooth and texture are computed by make_video_reference.py, selftest by make_jpeg_selftest.py.
// No video or third-party content is used. The references are Pillow decodes written by
// make_video_reference.py.
//
// The decoder is the firmware's JPEGDEC, built as the device's scalar path (-DNO_SIMD). The
// picture is filled with the same call order as player.cpp decodeFrame() and the same block
// geometry (pt::playercore::putJpegBlock), into a 320x180 RGB565 buffer.
//
// The error is measured in RGB565 units, against the reference truncated the way JPEGDEC
// truncates (R and B: 8-bit >> 3, G: 8-bit >> 2). Comparing in 8 bits would only measure the
// 5- and 6-bit quantisation (about 2 levels on R and B).
#include "test.h"
#include "player/player_core.h"
#include "player/jpeg_selftest_data.h"
#include "JPEGDEC.h"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

namespace {

constexpr int kW = 320;
constexpr int kH = 180;

[[noreturn]] void fail(const char* what, const std::string& detail) {
    std::fprintf(stderr, "FAIL video_decode: %s (%s)\n", what, detail.c_str());
    std::exit(1);
}

std::vector<uint8_t> readFile(const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) fail("cannot open", path);
    std::fseek(f, 0, SEEK_END);
    const long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (n <= 0) fail("empty file", path);
    std::vector<uint8_t> out((size_t)n);
    const size_t got = std::fread(out.data(), 1, out.size(), f);
    std::fclose(f);
    if (got != out.size()) fail("short read", path);
    return out;
}

bool isSpace(uint8_t c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t'; }

// Pixel bytes of a binary P6 reference: header "P6 320 180 255", then width*height*3 bytes.
std::vector<uint8_t> readReference(const std::string& path) {
    const std::vector<uint8_t> file = readFile(path);
    size_t p = 0;
    std::string tok[4];
    for (int i = 0; i < 4; ++i) {
        while (p < file.size() && isSpace(file[p])) ++p;
        while (p < file.size() && !isSpace(file[p])) tok[i] += (char)file[p++];
    }
    ++p;   // the single whitespace byte after maxval
    if (tok[0] != "P6" || tok[1] != "320" || tok[2] != "180" || tok[3] != "255") {
        fail("reference is not a 320x180 P6 picture", path);
    }
    if (file.size() - p < (size_t)kW * kH * 3) fail("reference is too short", path);
    return std::vector<uint8_t>(file.begin() + (long)p, file.begin() + (long)p + kW * kH * 3);
}

struct Picture {
    std::vector<uint16_t> px = std::vector<uint16_t>(kW * kH, 0);   // RGB565, native byte order
    std::vector<uint8_t> cover = std::vector<uint8_t>(kW * kH, 0);  // writes per pixel
};

// Stand-in for display::videoDraw(): pushImage semantics, src holds w pixels per row.
void putRows(Picture& pic, int x, int y, int w, int h, const uint16_t* src) {
    for (int r = 0; r < h; ++r) {
        for (int c = 0; c < w; ++c) {
            const int dx = x + c, dy = y + r;
            if (dx < 0 || dy < 0 || dx >= kW || dy >= kH) fail("block outside the picture", "draw");
            pic.px[dy * kW + dx] = src[r * w + c];
            pic.cover[dy * kW + dx]++;
        }
    }
}

// The JPEGDEC draw callback of player.cpp drawBlockCb() (no band pushes here).
int drawBlock(JPEGDRAW* d) {
    Picture* pic = static_cast<Picture*>(d->pUser);
    pt::playercore::putJpegBlock(d->x, d->y, d->iWidth, d->iHeight, d->iWidthUsed, d->pPixels,
        [pic](int x, int y, int w, int h, const uint16_t* src) { putRows(*pic, x, y, w, h, src); });
    return 1;
}

// The call order of player.cpp decodeFrame(): openRAM, setPixelType, setUserPointer, decode.
// pixelType: RGB565_LITTLE_ENDIAN (native) or RGB565_BIG_ENDIAN (the sprite's swap565 storage).
bool decodeFrame(std::vector<uint8_t>& jpeg, Picture& pic, int pixelType = RGB565_LITTLE_ENDIAN) {
    std::unique_ptr<JPEGDEC> dec(new JPEGDEC());
    if (!dec->openRAM(jpeg.data(), (int)jpeg.size(), drawBlock)) return false;
    dec->setPixelType(pixelType);
    dec->setUserPointer(&pic);
    if (dec->getWidth() != kW || dec->getHeight() != kH) return false;
    const bool ok = dec->decode(0, 0, 0) != 0;
    dec->close();
    return ok;
}

struct Error {
    double mean[3] = {0, 0, 0};   // mean absolute error per channel, RGB565 units (R, G, B)
    int worst[3] = {0, 0, 0};     // largest error per channel, RGB565 units
};

Error compare(const Picture& pic, const std::vector<uint8_t>& ref) {
    Error e;
    double sum[3] = {0, 0, 0};
    for (int i = 0; i < kW * kH; ++i) {
        const int v = pic.px[i];
        const int got[3] = {(v >> 11) & 31, (v >> 5) & 63, v & 31};
        const int want[3] = {ref[i * 3] >> 3, ref[i * 3 + 1] >> 2, ref[i * 3 + 2] >> 3};
        for (int k = 0; k < 3; ++k) {
            const int d = std::abs(got[k] - want[k]);
            sum[k] += d;
            if (d > e.worst[k]) e.worst[k] = d;
        }
    }
    for (int k = 0; k < 3; ++k) e.mean[k] = sum[k] / (kW * kH);
    return e;
}

// Every pixel must be written exactly once (partial MCU rows and right-edge blocks included).
void checkCoverage(const Picture& pic, const std::string& name) {
    for (int i = 0; i < kW * kH; ++i) {
        if (pic.cover[i] != 1) {
            fail("pixel written other than once",
                 name + " at " + std::to_string(i % kW) + "," + std::to_string(i / kW));
        }
    }
}

void decodeAndCompare(const std::string& name, const std::string& jpgPath,
                      const std::string& refPath, double maxMean, int maxWorst) {
    std::vector<uint8_t> jpeg = readFile(jpgPath);
    const std::vector<uint8_t> ref = readReference(refPath);
    Picture pic;
    if (!decodeFrame(jpeg, pic)) fail("JPEGDEC did not decode", jpgPath);
    checkCoverage(pic, name);
    const Error e = compare(pic, ref);
    std::printf("video %s: mean error R %.2f G %.2f B %.2f  worst R %d G %d B %d (RGB565 units)\n",
                name.c_str(), e.mean[0], e.mean[1], e.mean[2], e.worst[0], e.worst[1], e.worst[2]);
    for (int k = 0; k < 3; ++k) {
        if (e.mean[k] > maxMean || e.worst[k] > maxWorst) {
            fail("error above the threshold", name + " channel " + std::to_string(k));
        }
    }
}

const std::string kDir = "test/native/fixtures/video/";

}  // namespace

// Generated smooth picture: upsampling and IDCT differences are tiny here. Measured when this
// test was written: mean 0.20 / 0.18 / 0.31, worst 1 / 1 / 2.
TEST(video_smooth_picture_matches_reference) {
    decodeAndCompare("smooth", kDir + "smooth_320x180.jpg", kDir + "smooth_320x180.ref.ppm", 0.4, 2);
}

// Textured picture (4:2:0, about 10 KB, the size of the frames the server sends): film-like grain,
// hard edges and a chroma checkerboard. Pillow upsamples the chroma with a smoothing filter and
// JPEGDEC repeats each chroma sample, so the chroma edges give the larger error (measured when this
// test was written: mean 1.06 / 1.13 / 0.89, worst 12 / 13 / 11 in R / G / B). The thresholds guard
// against gross errors (channel swap, row or stride errors), not against upsampling differences.
TEST(video_textured_picture_matches_reference) {
    decodeAndCompare("texture", kDir + "texture_320x180.jpg", kDir + "texture_320x180.ref.ppm", 1.6, 20);
}

// ---- Big-endian output (the player's path) and the board self-test data ---------------------

namespace {

// Decodes a file with the big-endian pixel type and checks it against the native decode: each
// value must be the byte-swapped native value, pixel for pixel.
void checkBigEndianMatchesNative(const std::string& jpgPath) {
    std::vector<uint8_t> jpeg = readFile(jpgPath);
    Picture le, be;
    if (!decodeFrame(jpeg, le, RGB565_LITTLE_ENDIAN)) fail("native decode failed", jpgPath);
    if (!decodeFrame(jpeg, be, RGB565_BIG_ENDIAN)) fail("big-endian decode failed", jpgPath);
    checkCoverage(be, jpgPath);
    for (int i = 0; i < kW * kH; ++i) {
        const uint16_t n = le.px[i];
        const uint16_t swapped = (uint16_t)((n >> 8) | (n << 8));
        if (be.px[i] != swapped) {
            fail("big-endian output differs from the native output", jpgPath + " at " +
                 std::to_string(i % kW) + "," + std::to_string(i / kW));
        }
    }
}

// CRC-32 (IEEE, as zlib.crc32), over the native little-endian bytes of the picture.
uint32_t crc32Native(const std::vector<uint16_t>& px) {
    uint32_t crc = 0xFFFFFFFFu;
    for (uint16_t v : px) {
        for (int b = 0; b < 2; ++b) {
            crc ^= (uint8_t)(v >> (8 * b));
            for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return crc ^ 0xFFFFFFFFu;
}

}  // namespace

TEST(video_big_endian_output_is_the_swapped_native_output) {
    checkBigEndianMatchesNative(kDir + "smooth_320x180.jpg");
    checkBigEndianMatchesNative(kDir + "texture_320x180.jpg");
    checkBigEndianMatchesNative(kDir + "selftest_320x180.jpg");
}

// The embedded self-test data (src/player/jpeg_selftest_data.h, made by test/native/
// make_jpeg_selftest.py) must be the host's scalar decode of the embedded JPEG: exact equality at
// the sampled pixels and the same full-frame CRC-32. Otherwise the board check compares against
// the wrong picture.
TEST(selftest_reference_matches_host_decode) {
    namespace st = player::selftest;
    std::vector<uint8_t> jpeg(st::kSelftestJpeg, st::kSelftestJpeg + sizeof(st::kSelftestJpeg));
    Picture pic;
    if (!decodeFrame(jpeg, pic, RGB565_LITTLE_ENDIAN)) fail("selftest JPEG did not decode", "embedded");
    if (st::kImgW != kW || st::kImgH != kH || st::kStep != 4) fail("selftest geometry", "header");
    int mismatches = 0;
    for (int sy = 0; sy < st::kSamplesH; ++sy) {
        for (int sx = 0; sx < st::kSamplesW; ++sx) {
            const uint16_t got = pic.px[(sy * st::kStep) * kW + sx * st::kStep];
            if (got != st::kSelftestRef[sy * st::kSamplesW + sx]) ++mismatches;
        }
    }
    if (mismatches != 0) fail("selftest reference differs from the host decode", std::to_string(mismatches) + " samples");
    const uint32_t crc = crc32Native(pic.px);
    if (crc != st::kSelftestFullCrc32) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "crc 0x%08x, header 0x%08x", crc, (unsigned)st::kSelftestFullCrc32);
        fail("selftest full-frame CRC differs", buf);
    }
    std::printf("selftest picture: %d samples equal, crc32 0x%08x\n", st::kSamplesW * st::kSamplesH, crc);
}

