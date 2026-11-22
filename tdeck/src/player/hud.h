#pragma once
#ifdef ARDUINO
#include <Arduino.h>
#include <cstdint>

namespace player {
class Player;

// On-screen controls of the video player. The HUD is drawn into the back buffer
// (the sprite), in the top and bottom bands; the video area sits between them.
namespace hud {

// What the bottom band shows. The player repaints (and re-sends) the band only when
// this changes.
struct Bottom {
    bool visible = false;      // HUD on (auto-hides after 3 s)
    bool volShown = false;     // volume bar on (2 s after a volume change)
    int posSec = -1, durSec = -1;
    int posPx = -1, bufPx = -1;   // progress bar fills, pixels 0..300
    int state = -1;            // PlayerState
    int volume = -1;           // 0..100
    int spin = -1;             // Buffering: the spinner's head (0..7), advancing every 125 ms; else -1
    bool operator==(const Bottom& o) const {
        return visible == o.visible && volShown == o.volShown && posSec == o.posSec &&
               durSec == o.durSec && posPx == o.posPx && bufPx == o.bufPx &&
               state == o.state && volume == o.volume && spin == o.spin;
    }
    bool operator!=(const Bottom& o) const { return !(*this == o); }
};

// Auto-hide timer. init() at open, show() wakes the HUD (3 s), showVolume() (2 s).
void init(uint32_t nowMs);
void show(uint32_t nowMs);
bool visible(uint32_t nowMs);
void showVolume(uint32_t nowMs);

// Snapshot of what the bottom band should show now.
Bottom model(const Player& p, uint32_t nowMs);

// Drawing into the sprite. The caller holds the frame lock and the bus lock and
// sends the bands afterwards; nothing here touches the LCD.
void drawTop(const Player& p, bool visible);
void drawBottom(const Player& p, const Bottom& m);
// Text centred in the video area on black (loading, error).
void drawMessage(const char* text);

}} // namespace player::hud
#endif // ARDUINO
