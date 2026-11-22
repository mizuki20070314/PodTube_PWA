#pragma once
#include <cstdint>
#include "core/colours.h"

// Busy spinner: geometry and colours (App draws it, see core/app.cpp). Pure C++, so the host
// test (test/native/spinner_test.cpp) can check the ring and the fade.
//
// A ring of kDots dots, 45 degrees apart, clockwise from 12 o'clock. The head is the dot that
// shows the current frame; each dot behind it is one step dimmer, from TEXT at the head down to
// INACTIVE at the tail. The ring turns by one dot per frame.
namespace ui {
namespace spinner {

inline constexpr int kDots = 8;
inline constexpr int kRingR = 7;    // centre of a dot from the ring centre, px
inline constexpr int kDotR = 2;     // dot radius, px (a 5 px dot; neighbours are 5.4 px apart)
// The drawing reaches kRingR + kDotR from the ring centre on each side: 19 px across.
inline constexpr int kHalfExtent = kRingR + kDotR;
// The square the spinner is drawn in. The ring centre is at its middle.
inline constexpr int kSize = 20;
static_assert(2 * kHalfExtent + 1 <= kSize, "the ring must fit its square");

// Offsets of dot k from the ring centre.
inline constexpr int kDx[kDots] = {0, 5, 7, 5, 0, -5, -7, -5};
inline constexpr int kDy[kDots] = {-7, -5, 0, 5, 7, 5, 0, -5};

// How many steps dot `dot` lies behind the head (0 = the head itself, 7 = the tail).
constexpr int age(int dot, int head) {
    return ((head - dot) % kDots + kDots) % kDots;
}

// One channel of the fade: `from` at num = 0, `to` at num = kDots.
constexpr uint8_t mixChannel(int from, int to, int num) {
    return static_cast<uint8_t>(from + (to - from) * num / kDots);
}

// Colour of a dot `a` steps behind the head (RGB565). The head is TEXT; each step back is
// 1/kDots of the way from TEXT to INACTIVE, so the tail is INACTIVE plus one step.
constexpr uint16_t dotColour(int a) {
    if (a < 0) a = 0;
    if (a > kDots - 1) a = kDots - 1;
    const int num = kDots - a;   // kDots at the head, 1 at the tail
    return colours::rgb565(
        mixChannel(colours::INACTIVE_SPEC.r, colours::TEXT_SPEC.r, num),
        mixChannel(colours::INACTIVE_SPEC.g, colours::TEXT_SPEC.g, num),
        mixChannel(colours::INACTIVE_SPEC.b, colours::TEXT_SPEC.b, num));
}

} // namespace spinner
} // namespace ui
