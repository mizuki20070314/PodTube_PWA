#pragma once
// Board self-test of the video decoder (only does anything in a JPEG_SELFTEST=1 build; the default
// build has no test code). Called once from Player::init() at boot. It logs two lines with the
// "jpeg selftest:" prefix and returns. It uses PSRAM only, no display and no flash.
namespace player {
void jpegSelfTest();
}
