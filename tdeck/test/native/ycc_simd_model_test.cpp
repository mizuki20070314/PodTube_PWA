// Off-target check of the ESP32-S3 colour converter (JPEGDEC's s3_simd_420.S, used by the player).
// The assembly itself only runs on the board. This test models its arithmetic one lane at a time,
// following the instruction sequence of the .S file, and compares the model with the scalar
// formula of jpeg.inl (JPEGPixelLE) on every luma value and a grid of chroma values.
//
// The model assumes EE.VMUL.S16 keeps the low 16 bits of (product >> SAR) (the "wrap" model). The
// "sat" model (saturation to int16) is also run: it must be far from the scalar output, which
// shows why the board self-test (src/player/jpeg_selftest.cpp) measures the instruction.
#include "test.h"
#include <cstdint>
#include <algorithm>
#include <cstdlib>

namespace {

// Clamps and maxima take their arguments by value. std::min/std::max take const references, and under
// AddressSanitizer every temporary bound that way costs a fake-stack allocation: the million-sample
// grid below took minutes in the sanitizer build and well under a second without it.
int32_t clampI(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : (v > hi ? hi : v); }
int64_t clampL(int64_t v, int64_t lo, int64_t hi) { return v < lo ? lo : (v > hi ? hi : v); }
int32_t maxI(int32_t a, int32_t b) { return a > b ? a : b; }

int16_t sat16(int32_t v) { return (int16_t)clampI(v, -32768, 32767); }
int16_t wrap16(int32_t v) { return (int16_t)(uint16_t)(uint32_t)v; }

// EE.VMUL.S16 with SAR: (a * b) >> sar, then the 16-bit result.
template <bool kSat>
int16_t vmul16(int32_t a, int32_t b, int sar) {
    const int32_t p = a * b;     // exact: both operands are 16-bit
    const int32_t s = p >> sar;  // arithmetic shift (floor)
    return kSat ? sat16(s) : wrap16(s);
}

// The S3 kernel for one pixel (see s3_simd_420.S: the constants are {0x80, 113, 90, 22, 46, 1, 32, 2048}).
template <bool kSat>
uint16_t simdPixel(int Y, int Cb, int Cr) {
    const int16_t y = (int16_t)Y;
    const int16_t cb = sat16(Cb - 0x80);                    // vsubs.s16
    const int16_t cr = sat16(Cr - 0x80);
    const int16_t tcb = vmul16<kSat>(cb, 113, 6);           // Cb * 1.772 (scaled by 64, >> 6)
    const int16_t tcr = vmul16<kSat>(cr, 90, 6);            // Cr * 1.402
    int16_t B = sat16((int32_t)tcb + y);                    // vadds.s16 q6,q6,q0
    int16_t R = sat16((int32_t)tcr + y);                    // vadds.s16 q7,q7,q0
    const int16_t s1 = vmul16<kSat>(cb, 22, 0);             // Cb * 0.344 (scaled by 64)
    const int16_t s2 = vmul16<kSat>(cr, 46, 0);             // Cr * 0.714 (scaled by 64)
    const int16_t sum = sat16((int32_t)s1 + s2);            // vadds.s16 q3,q3,q4
    const int16_t sum6 = vmul16<kSat>(sum, 1, 6);           // vmul by 1 with SAR 6
    int16_t G = sat16((int32_t)y - sum6);                   // vsubs.s16 q3,q0,q3
    // vmax with 0 and vmin with 255, before the shifts
    B = (int16_t)clampI(B, 0, 255);
    R = (int16_t)clampI(R, 0, 255);
    G = (int16_t)clampI(G, 0, 255);
    const int16_t B5 = vmul16<kSat>(B, 1, 3);               // blue >> 3
    const int16_t G6 = vmul16<kSat>(G, 1, 2);               // green >> 2
    const int16_t R5 = vmul16<kSat>(R, 1, 3);               // red >> 3
    const int16_t Gs = vmul16<kSat>(G6, 32, 0);             // green << 5
    const int16_t Rs = vmul16<kSat>(R5, 2048, 0);           // red << 11
    return (uint16_t)((uint16_t)Rs | (uint16_t)Gs | (uint16_t)B5);
}

// JPEGPixelLE(): iY = Y << 12, the tables clamp (x >> 12) to 0..255, then the bit placement.
uint16_t scalarPixel(int Y, int Cb, int Cr) {
    const int64_t cb = Cb - 0x80, cr = Cr - 0x80;
    const int64_t iY = (int64_t)Y << 12;
    const int64_t iCBB = 7258 * cb, iCBG = -1409 * cb, iCRG = -2925 * cr, iCRR = 5742 * cr;
    auto clamp8 = [](int64_t v) -> int {
        const int64_t s = v >> 12;   // floor, as the C code does
        return (int)clampL(s, 0, 255);
    };
    const int b = clamp8(iCBB + iY);
    const int g = clamp8(iCBG + iCRG + iY);
    const int r = clamp8(iCRR + iY);
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

struct Diff {
    int maxR = 0, maxG = 0, maxB = 0;
};

// Every luma value, and chroma values in steps of 4 (256 x 64 x 64 triples): the sanitizer build of
// the native suite runs this in seconds. The arithmetic is linear in Cb and Cr between the clamps,
// so the step does not hide a systematic error.
template <bool kSat>
Diff compareAll() {
    Diff d;
    for (int Y = 0; Y < 256; ++Y) {
        for (int Cb = 0; Cb < 256; Cb += 4) {
            for (int Cr = 0; Cr < 256; Cr += 4) {
                const uint16_t a = simdPixel<kSat>(Y, Cb, Cr);
                const uint16_t s = scalarPixel(Y, Cb, Cr);
                d.maxR = maxI(d.maxR, std::abs((a >> 11) - (s >> 11)));
                d.maxG = maxI(d.maxG, std::abs(((a >> 5) & 63) - ((s >> 5) & 63)));
                d.maxB = maxI(d.maxB, std::abs((a & 31) - (s & 31)));
            }
        }
    }
    return d;
}

}  // namespace

// Every luma value and a grid of chroma values: the converter's arithmetic is within one level of a
// 5/6-bit channel from the scalar decoder. A larger difference would show as a visible colour error.
// (A full 256^3 sweep was also run once, offline: the same bound held for all 16.7 M triples.)
TEST(ycc_simd_model_matches_scalar_on_a_grid) {
    const Diff d = compareAll<false>();
    std::printf("ycc simd model (wrap): max |dR5| %d |dG6| %d |dB5| %d on the grid\n",
                d.maxR, d.maxG, d.maxB);
    ASSERT_TRUE(d.maxR <= 1);
    ASSERT_TRUE(d.maxG <= 1);
    ASSERT_TRUE(d.maxB <= 1);
}

// If the multiply saturated instead of wrapping, the same arithmetic would be far off: the red
// channel (x 2048) would clip at 0x7fff. The board self-test tells the two apart.
TEST(ycc_simd_model_with_saturating_multiply_is_detected) {
    const Diff d = compareAll<true>();
    std::printf("ycc simd model (sat): max |dR5| %d |dG6| %d |dB5| %d on the grid\n",
                d.maxR, d.maxG, d.maxB);
    ASSERT_TRUE(d.maxR >= 8 || d.maxG >= 8 || d.maxB >= 8);
}
