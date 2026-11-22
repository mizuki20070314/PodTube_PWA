#pragma once
#ifdef ARDUINO
#include <LovyanGFX.hpp>
#include <cstdint>

// The player's state icons, drawn with primitives instead of text marks: play (a triangle), pause (two
// bars), buffering (a spinner of eight dots), ended (a replay arrow), error (an exclamation mark). Used by
// the HUD's bottom band, the watch screen's mini bar, and the large icon shown over the picture for a
// moment when the pause state changes. Only LovyanGFX primitives: no font, no flash write.
namespace player { namespace stateicon {

enum class Kind : uint8_t { None, Play, Pause, Buffering, Ended, Error };

// The small icon is 13 x 13 px; (x, y) is its top-left corner.
constexpr int kSize = 13;

// Draws the small icon in fg. spin is the head of the buffering spinner (0..7, one step per 125 ms).
void draw(lgfx::LGFX_Sprite& c, Kind kind, int x, int y, uint16_t fg, int spin = 0);

// The large icon (Play or Pause) centred on (cx, cy): a disc of colour `disc` with the icon in fg. The
// disc has radius kLargeR. Nothing outside the disc is drawn.
constexpr int kLargeR = 28;
void drawLarge(lgfx::LGFX_Sprite& c, Kind kind, int cx, int cy, uint16_t disc, uint16_t fg);

}} // namespace player::stateicon
#endif // ARDUINO
