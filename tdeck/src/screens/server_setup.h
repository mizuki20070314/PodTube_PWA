#pragma once
#include "core/app.h"
#include "screens/common.h"
#include <memory>
#include <string>

class ServerSetupScreen : public Screen {
public:
    const char* name() const override { return "ServerSetupScreen"; }
  ServerSetupScreen() = default;
  ~ServerSetupScreen() override;
  void onEnter() override;
  void onLeave() override;
  void onEvent(const InputEvent&) override;
  void tick() override;
  void draw(lgfx::LGFX_Sprite& canvas, bool full) override;
private:
  enum Field { F_URL, F_KEY, F_HL, F_GL } field = F_URL;
  std::string url;
  std::string key;
  std::string hl;
  std::string gl;
  std::string status;
  bool testing = false;
  scr::Watchdog wd;
  // Cleared when the screen is left: the test task posts its result through it.
  std::shared_ptr<bool> alive = std::make_shared<bool>(true);
  void startTest();
  void saveAll();
};
