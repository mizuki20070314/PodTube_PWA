#!/usr/bin/env bash
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
# The video fixtures are synthetic pictures. Video frames from the server or a third party are not kept
# in the repository, so a stray copy stops the run.
if ls "$ROOT"/test/native/fixtures/video/frame_* >/dev/null 2>&1; then
  echo "native_test: remove test/native/fixtures/video/frame_* (video frames are not kept in the repository)" >&2
  exit 1
fi
INC="-I$ROOT/src -I$ROOT/test/native -I$ROOT/test/native/vendor -I$ROOT/include"
# ensure ArduinoJson header present
if [ ! -f "$ROOT/test/native/vendor/ArduinoJson.h" ]; then
  mkdir -p "$ROOT/test/native/vendor"
  curl -sL -o "$ROOT/test/native/vendor/ArduinoJson.h" https://github.com/bblanchon/ArduinoJson/releases/download/v7.4.3/ArduinoJson-v7.4.3.h
fi
# collect sources
SRCS="$ROOT/src/core/utf8.cpp $ROOT/src/ui/kana.cpp $ROOT/src/player/ptav.cpp $ROOT/src/player/avclock.cpp $ROOT/src/player/adpcm.cpp $ROOT/src/player/player_core.cpp $ROOT/src/net/parse.cpp $ROOT/src/core/store_codec.cpp $ROOT/src/net/http.cpp $ROOT/src/core/historymerge.cpp $ROOT/src/core/subimport.cpp $ROOT/src/ui/format.cpp $ROOT/src/ui/menu_model.cpp $ROOT/src/net/urlenc.cpp $ROOT/src/ui/hint_layout.cpp $ROOT/src/core/signin_poll.cpp"
TESTS="$ROOT/test/native/utf8_test.cpp $ROOT/test/native/kana_test.cpp $ROOT/test/native/ptav_test.cpp $ROOT/test/native/avclock_test.cpp $ROOT/test/native/adpcm_test.cpp $ROOT/test/native/store_test.cpp $ROOT/test/native/parse_test.cpp $ROOT/test/native/net_test.cpp $ROOT/test/native/historymerge_test.cpp $ROOT/test/native/subimport_test.cpp $ROOT/test/native/theme_test.cpp $ROOT/test/native/text_filter_test.cpp $ROOT/test/native/player_core_test.cpp $ROOT/test/native/ui_format_test.cpp $ROOT/test/native/menu_model_test.cpp $ROOT/test/native/urlenc_test.cpp $ROOT/test/native/charge_detect_test.cpp $ROOT/test/native/battery_icon_test.cpp $ROOT/test/native/jst_clock_test.cpp $ROOT/test/native/spinner_test.cpp $ROOT/test/native/ycc_simd_model_test.cpp $ROOT/test/native/hint_layout_test.cpp $ROOT/test/native/signin_poll_test.cpp"
# main runner
cat > /tmp/test_main.cpp <<'EOF'
#include "test.h"
int main(){ return runAll(); }
EOF
# JPEG decode check (test/native/video_decode_test.cpp): the firmware's JPEGDEC built as the
# device's scalar path (-DNO_SIMD). -D__LINUX__ selects the host headers and -U__aarch64__
# drops the NEON paths (this host is aarch64; the device is 32-bit). Both objects must use the
# same flags, because the JPEGDEC class layout depends on them.
JPEGDEC_SRC="$ROOT/.pio/libdeps/tdeck/JPEGDEC/src"
if [ ! -f "$JPEGDEC_SRC/JPEGDEC.cpp" ]; then
  echo "native_test: JPEGDEC not found in .pio/libdeps (run the firmware build once: pio run)" >&2
  exit 1
fi
JPEG_FLAGS="-DNO_SIMD -D__LINUX__ -U__aarch64__ -I$JPEGDEC_SRC"
# The library itself is built without sanitizers: its table setup shifts by negative counts
# (UBSan reports them), which the targets mask harmlessly. The test code keeps them.
g++ -std=c++17 -O1 $JPEG_FLAGS -c "$JPEGDEC_SRC/JPEGDEC.cpp" -o /tmp/jpegdec.o
g++ -std=c++17 -Wall -Wextra -O1 -fsanitize=address,undefined $INC $JPEG_FLAGS \
  -c "$ROOT/test/native/video_decode_test.cpp" -o /tmp/video_decode_test.o
g++ -std=c++17 -Wall -Wextra -O1 -fsanitize=address,undefined $INC \
  $SRCS $TESTS /tmp/test_main.cpp /tmp/jpegdec.o /tmp/video_decode_test.o -o /tmp/tdeck_tests -lpthread
cd "$ROOT"
/tmp/tdeck_tests