#pragma once
#include <cstdint>

// Charging detection from the battery voltage alone: the T-Deck has no charge-status pin.
// Input: the smoothed battery voltage in millivolts (the divider already undone), with the
// time of each reading from millis(). Output: charging or not. Pure C++ (no Arduino), so the
// host test can drive it with synthetic readings.
//
// Two windows, because the two signals move at different speeds:
//   * a charger connected near the top of the range lifts the reading at once, and a charge
//     in progress moves it only a few mV per minute, so a rise is measured over 2 minutes;
//   * unplugging or a load step drops the reading fast, so a fall is measured over 10 s.
//
// Charging starts when the reading is at or above kOnMv, or at or above kRiseMv and has
// risen by kRiseTrendMv or more over the last rise window.
// Charging stops when the reading is below kOffMv; or below kHoldMv with no rise over the
// last rise window (a full cell on the charger reads flat, so it is not charging); or the
// reading has fallen by kFallMv or more over the last fall window. After a fall the high level
// does not restart charging until the reading is below kOffMv, and a rise measured before the
// fall is discarded. The hold band (kHoldMv < kOnMv) stops noise at 4.25 V from toggling it.
//
// Known limits: a slow charge below kRiseMv reads "not charging", and so does a full cell on
// the charger, since no voltage signal tells it from a rested cell.
namespace charge_detect {
inline constexpr int kOnMv = 4250;
inline constexpr int kRiseMv = 4150;
inline constexpr int kHoldMv = 4230;
inline constexpr int kOffMv = 4100;
inline constexpr uint32_t kFallWindowMs = 10000;
inline constexpr int kFallMv = 10;
inline constexpr uint32_t kRiseWindowMs = 120000;
inline constexpr int kRiseTrendMv = 8;

class Detector {
public:
  // Feed one smoothed reading taken at nowMs. Returns the charging state after it.
  bool update(int mv, uint32_t nowMs) {
    if (!started_) {
      started_ = true;
      fallRefMv_ = mv;
      fallRefMs_ = nowMs;
      restartRise(mv, nowMs);
    }
    // Unsigned differences: the windows survive millis() wrapping.
    if (nowMs - fallRefMs_ >= kFallWindowMs) {
      fallMv_ = mv - fallRefMv_;
      fallRefMv_ = mv;
      fallRefMs_ = nowMs;
    }
    if (nowMs - riseRefMs_ >= kRiseWindowMs) {
      riseMv_ = mv - riseRefMv_;
      riseRefMv_ = mv;
      riseRefMs_ = nowMs;
    }
    if (charging_) {
      if (mv < kOffMv || (mv < kHoldMv && riseMv_ < kRiseTrendMv)) {
        charging_ = false;                 // on its own, or flat or easing below the hold level
      } else if (fallMv_ <= -kFallMv) {
        charging_ = false;                 // falling: unplugged or loaded
        blocked_ = true;
        restartRise(mv, nowMs);
      }
    } else {
      if (mv < kOffMv) blocked_ = false;   // clearly discharged: re-arm the level rule
      if (mv >= kOnMv && !blocked_) {
        charging_ = true;                  // steady high level
      } else if (mv >= kRiseMv && riseMv_ >= kRiseTrendMv) {
        charging_ = true;                  // rising near the top of the range
      }
    }
    return charging_;
  }

  bool charging() const { return charging_; }

private:
  void restartRise(int mv, uint32_t nowMs) {
    riseRefMv_ = mv;
    riseRefMs_ = nowMs;
    riseMv_ = 0;
  }

  bool started_ = false;
  bool charging_ = false;
  bool blocked_ = false;
  int fallRefMv_ = 0;
  uint32_t fallRefMs_ = 0;
  int fallMv_ = 0;
  int riseRefMv_ = 0;
  uint32_t riseRefMs_ = 0;
  int riseMv_ = 0;
};
} // namespace charge_detect
