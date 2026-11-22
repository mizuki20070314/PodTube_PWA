#pragma once
#include "core/app.h"
#include "screens/common.h"

class HwTestScreen : public Screen {
public:
    const char* name() const override { return "HwTestScreen"; }
  void onEnter() override;
  void onLeave() override;
  void onEvent(const InputEvent&) override;
  void tick() override;
  void draw(lgfx::LGFX_Sprite& canvas, bool full) override;
private:
  std::string lastEvent;
  uint32_t lastBeep = 0;
};
