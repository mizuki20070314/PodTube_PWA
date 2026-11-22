#pragma once
#include <cstddef>
#include <cstdint>

// Single choke point for every colour in the firmware.
//
// Colours are authored as RGB888 (#rrggbb) and converted to RGB565 exactly
// once, here.  Never pass an RGB888 hex literal (0x0F0F0F, 0xF1F1F1, ...) to
// a LovyanGFX draw call: 16-bit draw calls interpret it as RGB565, so
// 0x0F0F0F truncates to 0x0F0F, which is bright GREEN, not dark grey.
//
// This header is intentionally free of Arduino/LovyanGFX includes so the host
// test (test/native/theme_test.cpp) can verify the table numerically.
namespace colours {

constexpr uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
  return static_cast<uint16_t>(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
}

struct Spec {
  const char* name;
  uint8_t r, g, b;                 // intended RGB888 (#rrggbb)
  constexpr uint16_t value() const { return rgb565(r, g, b); }
};

// DESIGN.md §7: bg #0f0f0f, text #f1f1f1, meta #aaaaaa, red #ff0000 accent.
inline constexpr Spec BG_SPEC       {"BG",       0x0f, 0x0f, 0x0f};
inline constexpr Spec BG2_SPEC      {"BG2",      0x18, 0x18, 0x18};
inline constexpr Spec SURFACE_SPEC  {"SURFACE",  0x1a, 0x1a, 0x1a};
inline constexpr Spec TEXT_SPEC     {"TEXT",     0xf1, 0xf1, 0xf1};
inline constexpr Spec META_SPEC     {"META",     0xaa, 0xaa, 0xaa};
inline constexpr Spec ACCENT_SPEC   {"ACCENT",   0xff, 0x00, 0x00};
inline constexpr Spec FOCUS_SPEC    {"FOCUS",    0x1e, 0x29, 0x33};
inline constexpr Spec DIVIDER_SPEC  {"DIVIDER",  0x33, 0x33, 0x33};
inline constexpr Spec BUFFER_SPEC   {"BUFFER",   0x55, 0x55, 0x55};
inline constexpr Spec SUCCESS_SPEC  {"SUCCESS",  0x00, 0xff, 0x00};
inline constexpr Spec WARN_SPEC     {"WARN",     0xff, 0xcc, 0x00};
inline constexpr Spec WHITE_SPEC    {"WHITE",    0xff, 0xff, 0xff};
inline constexpr Spec BLACK_SPEC    {"BLACK",    0x00, 0x00, 0x00};
inline constexpr Spec INACTIVE_SPEC {"INACTIVE", 0x42, 0x42, 0x42};
inline constexpr Spec MODAL_SPEC    {"MODAL",    0x22, 0x22, 0x22};
inline constexpr Spec THUMB_SPEC    {"THUMB",    0x3a, 0x3a, 0x3a};
inline constexpr Spec VIDEO_SPEC    {"VIDEO_BG", 0x40, 0x40, 0x40};
inline constexpr Spec CHARGE_SPEC   {"CHARGE",   0x9a, 0xcd, 0x32};  // yellow-green: battery charging

inline constexpr uint16_t BG       = BG_SPEC.value();
inline constexpr uint16_t BG2      = BG2_SPEC.value();
inline constexpr uint16_t SURFACE  = SURFACE_SPEC.value();
inline constexpr uint16_t TEXT     = TEXT_SPEC.value();
inline constexpr uint16_t META     = META_SPEC.value();
inline constexpr uint16_t ACCENT   = ACCENT_SPEC.value();
inline constexpr uint16_t FOCUS    = FOCUS_SPEC.value();
inline constexpr uint16_t DIVIDER  = DIVIDER_SPEC.value();
inline constexpr uint16_t BUFFER   = BUFFER_SPEC.value();
inline constexpr uint16_t SUCCESS  = SUCCESS_SPEC.value();
inline constexpr uint16_t WARN     = WARN_SPEC.value();
inline constexpr uint16_t WHITE    = WHITE_SPEC.value();
inline constexpr uint16_t BLACK    = BLACK_SPEC.value();
inline constexpr uint16_t INACTIVE = INACTIVE_SPEC.value();
inline constexpr uint16_t MODAL    = MODAL_SPEC.value();
inline constexpr uint16_t THUMB    = THUMB_SPEC.value();
inline constexpr uint16_t VIDEO_BG = VIDEO_SPEC.value();
inline constexpr uint16_t CHARGE   = CHARGE_SPEC.value();

inline constexpr Spec kTable[] = {
  BG_SPEC, BG2_SPEC, SURFACE_SPEC, TEXT_SPEC, META_SPEC, ACCENT_SPEC,
  FOCUS_SPEC, DIVIDER_SPEC, BUFFER_SPEC, SUCCESS_SPEC, WARN_SPEC,
  WHITE_SPEC, BLACK_SPEC, INACTIVE_SPEC, MODAL_SPEC, THUMB_SPEC, VIDEO_SPEC, CHARGE_SPEC,
};
inline constexpr size_t kTableCount = sizeof(kTable) / sizeof(kTable[0]);

} // namespace colours
