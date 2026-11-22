#include "player/jpeg_selftest.h"
#if defined(ARDUINO) && defined(JPEG_SELFTEST) && JPEG_SELFTEST
//
// What it checks, on the board, in the same build as the player (SIMD on unless -DNO_SIMD):
//  1. The PIE multiply that the ESP32-S3 colour converter uses (EE.VMUL.S16 with SAR). The
//     converter multiplies the red channel by 2048. A multiply that saturates to int16 turns
//     31*2048 into 0x7fff; one that keeps the low 16 bits gives 0xf800. The line says which.
//  2. The embedded test picture (8 colour bars over a gradient, 4:2:0, 320x180) decoded three
//     times with the player's pixel type (RGB565_BIG_ENDIAN, the sprite's storage) and compared
//     with the scalar decode made on the host (test/native/make_jpeg_selftest.py). Every 4th
//     pixel is compared. The converter's arithmetic differs from the scalar one by at most one
//     level of a 5/6-bit channel, so a PASS needs max error <= 1 on every channel and a mean
//     error <= 0.5. Anything bigger means the colour converter or its layout is wrong.
//
// Output (read it on the serial monitor, 115200 baud):
//   jpeg selftest: pie vmul.s16 31*2048 -> 0xNNNN (wrap 0xf800, sat 0x7fff) => wrap|sat|other; ...
//   jpeg selftest: mae=R/G/B max=R/G/B over2=N samples=10800 PASS|FAIL dec=NNNNNus (runs a/b/c us, simd=on)
// (samples = 3 runs x 3600 sampled pixels; dec = the fastest run)
//
#include <Arduino.h>
#include <esp_heap_caps.h>
#include <JPEGDEC.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <new>
#include "core/log.h"
#include "player/jpeg_selftest_data.h"

namespace player {
namespace {

// ---- 1. PIE multiply probe ----------------------------------------------------------------
// out[i] = (a[i] * b[i]) >> sar, computed by EE.VMUL.S16 on the board (the host branch is a
// plain model, for compiles without the Xtensa target).
void pieVmul16(const int16_t* a, const int16_t* b, int sar, int16_t* out) {
#if defined(__XTENSA__)
    asm volatile(
        "ee.vld.128.ip q0, %[a], 0 \n\t"
        "ee.vld.128.ip q1, %[b], 0 \n\t"
        "wsr.sar %[s] \n\t"
        "ee.vmul.s16 q2, q0, q1 \n\t"
        "ee.vst.128.ip q2, %[o], 0 \n\t"
        :
        : [a] "r"(a), [b] "r"(b), [s] "r"(sar), [o] "r"(out)
        : "memory");
#else
    for (int i = 0; i < 8; i++) out[i] = (int16_t)(((int32_t)a[i] * (int32_t)b[i]) >> sar);
#endif
}

const char* classifyVmul(int16_t wrapOrSat) {
    if (wrapOrSat == (int16_t)0xf800) return "wrap";
    if (wrapOrSat == 0x7fff) return "sat";
    return "other";
}

void runPieProbe() {
    alignas(16) int16_t a[8] = {31, -100, 100, -33, 0, 0, 0, 0};
    alignas(16) int16_t b[8] = {2048, 1, 1, 1, 0, 0, 0, 0};
    alignas(16) int16_t o[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    pieVmul16(a, b, 0, o);                 // lane 0: the red channel's 31 * 2048
    const int16_t red = o[0];
    alignas(16) int16_t c[8] = {-100, 100, -33, 33, 0, 0, 0, 0};
    alignas(16) int16_t d[8] = {1, 1, 1, 1, 0, 0, 0, 0};
    alignas(16) int16_t r[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    pieVmul16(c, d, 6, r);                 // rounding: floor gives -2, 1, -1, 0
    LOGI("jpeg selftest: pie vmul.s16 31*2048 -> 0x%04x (wrap 0xf800, sat 0x7fff) => %s; "
         "(-100*1)>>6 -> %d, (100*1)>>6 -> %d, (-33*1)>>6 -> %d (floor -2, 1, -1)",
         (unsigned)(uint16_t)red, classifyVmul(red), (int)r[0], (int)r[1], (int)r[2]);
}

// ---- 2. Picture check ----------------------------------------------------------------------
struct Ctx {
    uint16_t* frame;   // 320 x 180, the decoder's output order (big-endian RGB565)
};

// The draw callback of the player, without the panel: blocks go to the frame buffer.
int drawCb(JPEGDRAW* d) {
    Ctx* c = static_cast<Ctx*>(d->pUser);
    for (int r = 0; r < d->iHeight; r++) {
        const int y = d->y + r;
        if (y < 0 || y >= selftest::kImgH) continue;
        for (int k = 0; k < d->iWidthUsed; k++) {
            const int x = d->x + k;
            if (x < 0 || x >= selftest::kImgW) continue;
            c->frame[y * selftest::kImgW + x] = d->pPixels[r * d->iWidth + k];
        }
    }
    return 1;
}

// One decode with the production call order (player.cpp decodeFrame): openRAM, then the pixel
// type and the user pointer, then decode.
bool decodeOnce(JPEGDEC* jpeg, const uint8_t* jpg, size_t len, uint16_t* frame, uint32_t& usOut) {
    Ctx ctx{frame};
    const uint32_t t0 = (uint32_t)micros();
    bool ok = jpeg->openRAM(const_cast<uint8_t*>(jpg), (int)len, drawCb) != 0;
    if (ok) {
        jpeg->setPixelType(RGB565_BIG_ENDIAN);
        jpeg->setUserPointer(&ctx);
        ok = jpeg->getWidth() == selftest::kImgW && jpeg->getHeight() == selftest::kImgH &&
             jpeg->decode(0, 0, 0) != 0;
        jpeg->close();
    }
    usOut = (uint32_t)micros() - t0;
    return ok;
}

struct Stats {
    double sum[3] = {0, 0, 0};   // error per channel, RGB565 units
    int worst[3] = {0, 0, 0};
    int over2 = 0;               // samples with an error of 2 or more on some channel
    int samples = 0;
};

void comparePicture(const uint16_t* frame, Stats& st) {
    for (int sy = 0; sy < selftest::kSamplesH; sy++) {
        for (int sx = 0; sx < selftest::kSamplesW; sx++) {
            const int x = sx * selftest::kStep, y = sy * selftest::kStep;
            const uint16_t sw = frame[y * selftest::kImgW + x];
            const uint16_t got = (uint16_t)((sw >> 8) | (sw << 8));   // big-endian bytes -> value
            const uint16_t want = selftest::kSelftestRef[sy * selftest::kSamplesW + sx];
            const int g[3] = {(got >> 11) & 31, (got >> 5) & 63, got & 31};
            const int w[3] = {(want >> 11) & 31, (want >> 5) & 63, want & 31};
            int here = 0;
            for (int k = 0; k < 3; k++) {
                const int e = std::abs(g[k] - w[k]);
                st.sum[k] += e;
                if (e > st.worst[k]) st.worst[k] = e;
                if (e > here) here = e;
            }
            if (here >= 2) st.over2++;
            st.samples++;
        }
    }
}

void runPictureCheck() {
    const size_t jpgLen = sizeof(selftest::kSelftestJpeg);
    const size_t frameBytes = (size_t)selftest::kImgW * selftest::kImgH * 2;
    // The JPEG and the decoder object go to PSRAM, as in the player (the decoder's working
    // buffers are large and the internal RAM is needed for TLS).
    uint8_t* jpg = static_cast<uint8_t*>(heap_caps_malloc(jpgLen, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    uint16_t* frame = static_cast<uint16_t*>(heap_caps_malloc(frameBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    void* mem = heap_caps_malloc(sizeof(JPEGDEC), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!jpg || !frame || !mem) {
        LOGE("jpeg selftest: no PSRAM for the test (jpg=%p frame=%p dec=%p)", (void*)jpg, (void*)frame, mem);
        if (jpg) heap_caps_free(jpg);
        if (frame) heap_caps_free(frame);
        if (mem) heap_caps_free(mem);
        return;
    }
    std::memcpy(jpg, selftest::kSelftestJpeg, jpgLen);
    JPEGDEC* jpeg = new (mem) JPEGDEC();

    uint32_t us[3] = {0, 0, 0};
    bool ok = true;
    Stats st;
    for (int run = 0; run < 3; run++) {
        std::memset(frame, 0, frameBytes);
        if (!decodeOnce(jpeg, jpg, jpgLen, frame, us[run])) {
            LOGE("jpeg selftest: decode failed (run %d, error %d)", run + 1, jpeg->getLastError());
            ok = false;
            break;
        }
        comparePicture(frame, st);             // every run is compared; the statistics add up
    }
    if (ok) {
        const double n = st.samples > 0 ? st.samples : 1;
        const double mae[3] = {st.sum[0] / n, st.sum[1] / n, st.sum[2] / n};
        const bool pass = st.worst[0] <= 1 && st.worst[1] <= 1 && st.worst[2] <= 1 &&
                          mae[0] <= 0.5 && mae[1] <= 0.5 && mae[2] <= 0.5;
        const uint32_t dec = us[0] < us[1] ? (us[0] < us[2] ? us[0] : us[2]) : (us[1] < us[2] ? us[1] : us[2]);
#ifdef NO_SIMD
        const char* simd = "off";
#else
        const char* simd = "on";
#endif
        LOGI("jpeg selftest: mae=%.3f/%.3f/%.3f max=%d/%d/%d over2=%d samples=%d %s dec=%luus "
             "(runs %lu/%lu/%lu us, simd=%s)",
             mae[0], mae[1], mae[2], st.worst[0], st.worst[1], st.worst[2], st.over2, st.samples,
             pass ? "PASS" : "FAIL", (unsigned long)dec,
             (unsigned long)us[0], (unsigned long)us[1], (unsigned long)us[2], simd);
    }
    heap_caps_free(mem);
    heap_caps_free(frame);
    heap_caps_free(jpg);
}

}  // namespace

void jpegSelfTest() {
    LOGI("jpeg selftest: start (picture %dx%d, %u bytes, reference %d samples, crc32 0x%08lx)",
         selftest::kImgW, selftest::kImgH, (unsigned)sizeof(selftest::kSelftestJpeg),
         selftest::kSamplesW * selftest::kSamplesH, (unsigned long)selftest::kSelftestFullCrc32);
    runPieProbe();
    runPictureCheck();
}

}  // namespace player

#endif  // ARDUINO && JPEG_SELFTEST
