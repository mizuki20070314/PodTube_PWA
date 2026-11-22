#pragma once
#include <cstdint>
#include "core/colours.h"

// Status-bar battery: geometry and drawing. Pure C++ so the host test can check the pixels;
// the draw code needs only fillRect() and drawRect() from the target (LGFX device or sprite).
//
//   not charging: white outline and terminal, white level fill, black empty part
//   charging:     the same in yellow-green, with a lightning bolt centred in the body:
//                 yellow-green where it lies on the empty part, black where it lies on the fill.
namespace battery_icon {
// Outline and terminal: the same place and size as before the charging icon.
inline constexpr int kX = 280, kY = 2, kW = 24, kH = 12;
// Inside the outline: the empty part and the level fill (22 x 10).
inline constexpr int kInnerX = kX + 1, kInnerY = kY + 1;
inline constexpr int kInnerW = kW - 2, kInnerH = kH - 2;

// One-pixel-high span of the bolt: row dy, columns x0..x1 inclusive, relative to the bolt
// origin. Spans rather than fillTriangle: at this size the triangles leave slivers.
struct Span {
  int dy;
  int x0;
  int x1;
};
inline constexpr int kBoltW = 6, kBoltH = 8;
inline constexpr int kBoltX = kInnerX + (kInnerW - kBoltW) / 2;   // 289: centred on the body
inline constexpr int kBoltY = kInnerY + (kInnerH - kBoltH) / 2;   // 4: centred on the body
inline constexpr Span kBolt[] = {
  {0, 4, 5}, {1, 3, 4}, {2, 2, 3}, {3, 1, 4},
  {4, 3, 4}, {5, 2, 3}, {6, 1, 2}, {7, 0, 1},
};

// Level fill in pixels for pct (0..100), kept inside the outline.
inline constexpr int fillWidth(int pct) {
  const int w = kInnerW * pct / 100;
  return w < 0 ? 0 : (w > kInnerW ? kInnerW : w);
}

template <typename D>
void draw(D& d, int pct, bool charging) {
  const uint16_t ink = charging ? colours::CHARGE : colours::WHITE;
  d.fillRect(kInnerX, kInnerY, kInnerW, kInnerH, colours::BLACK);   // empty part
  d.drawRect(kX, kY, kW, kH, ink);                                  // outline
  d.fillRect(kX + kW, kY + 3, 3, 6, ink);                           // terminal
  const int fill = fillWidth(pct);
  if (fill > 0) d.fillRect(kInnerX, kInnerY, fill, kInnerH, ink);   // level
  if (!charging) return;

  // Bolt: left of the fill end it is black (on the fill), right of it yellow-green (on empty).
  const int fillEnd = kInnerX + fill;
  for (const Span& s : kBolt) {
    const int y = kBoltY + s.dy;
    const int xa = kBoltX + s.x0;
    const int xb = kBoltX + s.x1 + 1;                               // exclusive
    const int split = fillEnd < xa ? xa : (fillEnd > xb ? xb : fillEnd);
    if (split > xa) d.fillRect(xa, y, split - xa, 1, colours::BLACK);
    if (xb > split) d.fillRect(split, y, xb - split, 1, colours::CHARGE);
  }
}
} // namespace battery_icon
