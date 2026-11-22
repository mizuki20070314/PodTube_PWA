#pragma once
#include "core/app.h"
#include "screens/common.h"
#include <string>
#include <vector>

// Wi-Fi setup: scan -> pick a network -> password -> connect.
// Back leaves the list; in the password step Backspace on an empty field and
// ESC go back to the list.
class WifiSetupScreen : public Screen {
public:
    const char* name() const override { return "WifiSetupScreen"; }
  void onEnter() override;
  void onLeave() override;
  void onEvent(const InputEvent&) override;
  void tick() override;
  void draw(lgfx::LGFX_Sprite& canvas, bool full) override;
private:
  enum State { SCANNING, LIST, PASSWORD, CONNECTING } state = SCANNING;
  std::vector<std::string> ssids;
  int sel = 0;
  std::string password;
  std::string status;
  bool scanning = false;
  uint32_t scanStart = 0;
  int connectTicks = 0;   // the "connecting" frame is drawn before the blocking connect
  scr::Watchdog wd;
  void doConnect();
};
