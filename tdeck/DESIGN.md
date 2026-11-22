# PodTube for LilyGO T-Deck Plus — design (the contract every module follows)

Native ESP32-S3 firmware (Arduino core 3.x on PlatformIO, **not** Linux) that is a client of the existing
PodTube server (`srv/`, deployed at `https://my-dev.sakura.ne.jp/podtube/api.cgi/`). Same role as `m17/` (LÖVE
client) and `esp32/podtube_amoled/` (an earlier ESP32 prototype: read it, reuse what works, do not copy its flaws).

Flashing this firmware replaces the Linux image on the board. Full ROM backups exist in
`C:\Users\mizuk\esp32s3-linux\backup\` (do not touch them). Nobody flashes the board without the user's OK.

## 1. Hardware (T-Deck Plus, ESP32-S3FN16R8: 16 MB flash, 8 MB OPI PSRAM)

| What | Pins / bus | Notes |
|---|---|---|
| Peripheral power | GPIO10 | **drive HIGH first thing in setup()** (LCD, keyboard, touch, amp, LoRa) |
| LCD ST7789V 240x320 | SPI: SCK 40, MOSI 41, MISO 38; CS 12, DC 11, RST none; BL 42 | landscape 320x240, RGB565, invert on, write clock 80 MHz (`PT_LCD_WRITE_HZ` in `hal/display.cpp`; verified noise-free by the user, 2026-11-21; 40 MHz also works) |
| Backlight | GPIO42 | PWM (LEDC) brightness |
| SD card | CS 39 (shares SPI with LCD) | FAT; keep CS high when unused |
| LoRa SX1262 | CS 9 | not used: **keep CS HIGH** (shares the SPI bus) |
| I2C | SDA 18, SCL 8 | keyboard 0x55, GT911 touch 0x5D (or 0x14), ES7210 mic 0x40 (unused) |
| Keyboard (ESP32-C3 MCU) | I2C 0x55, INT 46 | see §6 and `C:\Users\mizuk\esp32s3-linux\kernel-work\overlay\drivers\input\keyboard\tdeck-keyboard.c` |
| Trackball | UP 3, DOWN 15, LEFT 1, RIGHT 2, CLICK 0 | one pulse per detent, active low; count edges in ISRs |
| Touch GT911 | I2C, INT 16 | coordinates must be mapped to the 320x240 landscape screen; make the transform configurable |
| Speaker MAX98357A | I2S: BCK 7, WS 5, DOUT 6 | mono, any sample rate; 16-bit |
| Battery | ADC GPIO4 (divider x2) | show % in the status bar |

Board facts already proven under Linux are in `C:\Users\mizuk\esp32s3-linux\T-DECK-PLUS-SPEC.md` (§2).

## 2. Project layout (`tdeck/`)

```
tdeck/
  platformio.ini          env:tdeck (esp32-s3, 16MB, qio_opi PSRAM, partitions.csv); owner: CORE
  partitions.csv          nvs, phy, factory app (~7 MB), littlefs (rest)
  include/config.example.h  compile-time defaults (server URL, access key, Wi-Fi); include/config.h is git-ignored
  src/main.cpp            setup(): power -> display -> input -> storage -> settings -> wifi -> app.run()
  src/hal/                board.h (pins), display.*, input.*, audio_out.*, power.*, sdcard.*, touch.*
  src/core/               app.* (screen stack + event loop), settings.*, storage.*, wifi_mgr.*, i18n.*, log.h, utf8.*
  src/ui/                 theme.h, gfx helpers, widgets (list, text field, dialog, toast, progress, status bar), kana.*
  src/net/                http.* (HTTPS client, keep-alive), api.* (endpoints), models.h, parse.* (JSON->models), thumbs.*
  src/player/             ptav.* (stream parser), source.* (HTTP / file), player.* (audio+video+clock), hud.*
  src/screens/            one file per screen
  test/native/            host unit tests of the portable modules (g++ in WSL, script tools/native_test.sh)
  tools/                  host scripts (native tests, serial screenshot, API sample capture)
  README.md               Japanese user/dev guide
```

Portable modules (**no Arduino.h**, only the C++17 standard library and ArduinoJson 7): `core/utf8.*`, `ui/kana.*`,
`player/ptav.*`, `player/avclock.*`, `net/models.h`, `net/parse.*`, `core/store_codec.*`. They are unit-tested on the host.

Libraries (platformio.ini `lib_deps`): `lovyan03/LovyanGFX@^1.2`, `bblanchon/ArduinoJson@^7`, `bitbank2/JPEGDEC@^1.6`.
Arduino core 3.x is installed locally (`~/.platformio/platforms/espressif32` 8.0.0, framework 3.3.x): use `ESP_I2S.h`,
`NetworkClientSecure`/`WiFiClientSecure`, `esp_crt_bundle` for TLS, `LittleFS`, `SD`, `Preferences`.

Build: `python -m platformio run -d tdeck` (use `PLATFORMIO_BUILD_DIR=<own dir>` when several builds run at once).

## 3. Server protocol

All JSON calls: `GET|POST {base}/api.cgi/<route>` with headers `X-PT-Key: <access key>`, `X-PT-Hl: ja|en`,
`X-PT-Gl: JP`, `X-PT-Visitor: <visitor>` (remember `_visitor` from any response and send it back), and when signed in
`X-PT-Token: <access token>`. Errors: HTTP 4xx/5xx with `{"error":{"code","message","status"}}`; code `botcheck`
(429) = YouTube blocks the server's IP (show a clear message, nothing else to do). Server code: `srv/podtube/api.py`
(routes at the bottom), shapes in `srv/podtube/parsers.py`, client usage examples in `m17/app/core/*.lua`, `web/js/04-api.js`.

| route | method | use |
|---|---|---|
| `home` | POST `{"seen":[ids],"fresh":false}` | home feed: `{items:[feed item], continuation?}` |
| `continuation` | POST `{"token","endpoint"}` | next page of any feed |
| `search?q=&sort=&date=&kind=&dur=` | GET | results |
| `suggest?q=` | GET | `{suggestions:[str]}` |
| `watch?v=` | GET | video page: details, description, related, comments token, chapters |
| `play?v=` | GET | opens a relay session: `{sid, title, author, duration, heights, ...}` |
| `channel?id=`, `channeltab?id=&params=` | GET | channel |
| `playlist?id=` | GET | playlist |
| `comments` | POST `{"token"}` | comments page |
| `reel/seq?seed=`, `reel/item?v=` | GET | shorts |
| `auth/device`, `auth/poll`, `auth/refresh` | POST | Google device-code sign-in |
| `acct/*` | | account features (signed in) |
| `av/<sid>?...` | GET | **new**: the T-Deck A/V stream (below) |

Feed items: `{"type":"video","video":{id,title,channelName,channelId,views,published,duration,thumbnail,isShort,isLive,...}}`,
`{"type":"channel","channel":{...}}`, `{"type":"playlist","playlist":{...}}`, `{"type":"shorts","videos":[...]}`,
`{"type":"text","text":"..."}`. Always filter big documents with an ArduinoJson filter and allocate the document in PSRAM.

Thumbnails: fetch directly from `https://i.ytimg.com/vi/<id>/mqdefault.jpg` (320x180) and decode at 1/2 or 1/4 scale.

### 3.1 PTAV stream (`GET api.cgi/av/<sid>`) — owner: SRV, consumer: PLAYER

Query: `t` start position in seconds (float, default 0), `w` (default 320, max 480), `h` (default 180, max 360),
`fps` (default 10, 1..30; the firmware asks for its setting, 10|12|15|20|24|30, default 30), `q` JPEG quality as
ffmpeg `-q:v` (2..31, default 8), `rate` audio sample rate
(8000|11025|16000|22050|32000|44100, default 22050), `video` 0|1 (default 1), `audio` 0|1 (default 1).

**Bandwidth at 30 fps (measured 2026-11-21, devserver in WSL, ffmpeg 6.1.1 = the Sakura host's version, the video
dQw4w9WgXcQ, 20 s from t = 0, 60, 120, 180 s; `q` = `-q:v`; audio ADPCM 22.05 kHz = 11 KB/s):**

| q | mean video frame | video KB/s (per segment) | total KB/s, mean (range) | worst 1 s window (range) |
|---|---|---|---|---|
| 8 | 3800–4240 B | 112–124 | 122–135 | 150–187 |
| 10 | 3340–3750 B | 98–110 | 109–121 | 132–166 |
| 12 | 2970–3350 B | 87–98 | 98–109 | 118–149 |

(KB = 1024 bytes. The total includes the ADPCM audio, 11 KB/s.)

The device pulled 200–320 KB/s in earlier tests. The firmware therefore asks for **q = 10 from 24 fps up**
(`pt::playercore::videoQForFps`; the quality setting is kept below 24 fps). At 30 fps and q = 10 the stream needs
about 110–120 KB/s on average, which leaves room for the peaks. `ptav_check.py --fps 30` passes (8 s of media).
The picture is scaled to fit `w`x`h` keeping the aspect ratio and padded with black to exactly `w`x`h`.
Response `Content-Type: application/x-podtube-av`, no Content-Length, streamed as produced (ffmpeg runs no faster than
the client reads: TCP back-pressure), all integers little-endian:

```
header (24 bytes):
  0  char[4] "PTAV"
  4  u8      version = 1
  5  u8      flags   bit0 = has video, bit1 = has audio
  6  u16     width
  8  u16     height
  10 u8      fps
  11 u8      channels (1)
  12 u32     audio sample rate
  16 u32     start position, ms (= t)
  20 u32     duration of the media, ms (0 = unknown / live)
chunks (12-byte header + payload), in non-decreasing pts order:
  0  u8      type: 'V' (0x56) one baseline JPEG frame | 'A' (0x41) PCM s16le mono block (~100 ms)
                   'E' (0x45) end of stream, len 0 | 'X' (0x58) error, payload = UTF-8 JSON {"code","message"}
  1  u8[3]   reserved (0)
  4  u32     pts, ms of media time (the first chunk of a stream started at t has pts ≈ t*1000)
  8  u32     payload length
```

**Audio codec (added after measuring: PCM 22.05 kHz = 44 KB/s, more than half of the 83 KB/s stream).** Query
`acodec=pcm|adpcm` (default `pcm`). With `adpcm` the header flags get bit2 (0x04) and audio chunks have type
'P' (0x50) instead of 'A': IMA ADPCM exactly as Python's `audioop.lin2adpcm` produces it (first sample in the HIGH
nibble), each chunk independently decodable:

```
'P' payload: i16 predictor (state before the first sample), u8 step index (0..88), u8 reserved = 0,
             then (len-4) bytes = 2*(len-4) samples, high nibble first
```

The firmware asks for `acodec=adpcm` by default (11 KB/s at 22.05 kHz). Decoder: `src/player/adpcm.{h,cpp}`
(portable, tested natively against vectors produced by `audioop`).

Video frame i has pts = start + i*1000/fps; audio sample n has pts = start + n*1000/rate. The same format is used
for files saved to the SD card (downloads), so the player reads from an abstract byte source.

## 4. Firmware architecture

- **Tasks**: Arduino `loop()` task on core 1 runs the UI (`App::tick()` ~ every 10 ms, redraws only what changed).
  The player owns three FreeRTOS tasks while playing: `av_net` (reads the source, parses PTAV, fills buffers; core 0),
  `av_audio` (I2S writer, highest priority; core 1), `av_video` (JPEG decode + LCD push; core 1). Network JSON calls
  run in a worker task (`net::Worker`) and complete through a callback queue drained by `App::tick()` so the UI never
  blocks; screens show a spinner meanwhile.
- **Memory**: internal RAM is for stacks, DMA line buffers and TLS. Everything large lives in PSRAM
  (`ps_malloc`, `heap_caps_malloc(..., MALLOC_CAP_SPIRAM)`, ArduinoJson allocator on PSRAM): JSON documents, thumbnail
  cache (LRU, decoded RGB565), A/V buffers (audio ring ≥ 8 s, video ring of compressed JPEG frames ≥ 2 s), the frame
  buffer (`320x180` RGB565). Never keep two TLS connections more than necessary (each costs ~45 KB internal RAM):
  JSON API (keep-alive), thumbnails (keep-alive to i.ytimg.com), A/V stream.
- **Display**: LovyanGFX `LGFX` class in `hal/display.*`; use sprites (PSRAM) for list rendering; Japanese text with
  LovyanGFX built-in fonts (`fonts::lgfxJapanGothicP_16` for titles, `fonts::lgfxJapanGothicP_12` for meta; check the
  flash size and pick sizes that fit). Glyphs missing from the font must not break layout.
- **Screens** derive from `Screen` (`core/app.h`): `onEnter()`, `onLeave()`, `onEvent(const InputEvent&)`, `tick()`,
  `draw(bool full)`. `App` keeps a stack (`push`, `pop`, `replace`), a status bar (time, Wi-Fi, battery, now-playing
  icon) and toasts.
- **Settings** (`core/settings.*`, NVS via Preferences): server base URL, access key, hl/gl, Wi-Fi networks (up to 5),
  volume, brightness, video size/fps/quality, audio rate, autoplay, theme, font size, signed-in tokens.
- **Local data** (`core/storage.*`, LittleFS JSON files, written atomically: write tmp + rename): history (≤ 200,
  with resume position), subscriptions (local, like the PWA when signed out), watch later, search history (≤ 30).

## 5. Player behaviour

- Start: `play?v=` → sid → open `av/<sid>?t=<resume>&w=320&h=180&fps=<setting>&rate=<setting>`; start audio when
  ≥ 1.0 s of audio is buffered; the clock is the audio clock (samples handed to I2S minus the I2S/DMA latency).
- Video: show the newest frame with pts ≤ clock; drop frames later than one frame period; never wait for video.
  Picture 320x180 centred; top 30 px and bottom 30 px bands show title / progress bar / time (HUD, toggled). The
  bottom band also carries a key hint on its last rows (the 12 px font is 14 rows: hint 226–239, progress 222–225).
- **Frame budget at 30 fps** (33.3 ms per frame). Board, 2026-11-21: the JPEG decode of the self-test picture
  (SIMD colour converter) takes 21 ms. During 30 fps playback the decode measured 28-29 ms, and the same video at
  24 fps 18-26 ms; the cause is not yet known (see the diagnostics below). The panel's band DMA at 80 MHz (the
  default) moves 115 KB in about 12 ms of wire time (40 MHz: about 23 ms), overlapped with the decode: band k is sent
  when its MCU rows are decoded. Estimated frame time at 80 MHz: first band (≈3 ms) plus the bands (≈12 ms), about
  15 ms of panel time, so the decode is the limit. Without SIMD the decode alone is ≈34 ms, which does not fit.
  `dec` in the diagnostics excludes the panel's final wait since this version; `push` includes it.
- **Step-down**: a 5 s window is bad when more than 10 % of the frames that came due were dropped late or failed to
  decode. Two bad windows in a row step the rate down 30 → 24 → 20 → 15 → 12 (`pt::playercore::nextLowerFps`), at
  most four times per session, and reconnect at the current position. Nothing counts during the first 3 s after a
  (re)connection, and a window with fewer than 10 due frames is not judged. Decode time alone never steps the rate
  down. Each step is logged (`player: step-down to N fps`). Below 12 fps there is no step.
- **Reconnect** (a stream cut, a stall, a step-down, or an expired session). A cut is an end of the socket, a
  transport error, or 15 s in a row without data while the reader wants data (a server that stops sending without
  closing would otherwise leave the playback in Buffering forever). The new connection resumes at the
  reader's position: the end of the audio taken from the stream. The rings keep what they hold, the clock and the
  buffering state continue, and chunks the rings already hold are skipped. The audio the rings hold plays on while
  the new connection starts, so a reconnect that finishes within the buffered lead (up to 6 s) is not heard. The
  session id is reused: `/play` runs again only when the session has expired (HTTP 410), at most once per reopen.
  The stream is plain HTTP, so a reconnect costs one request and no TLS handshake. A seek starts over. Reopens are
  budgeted: two in a row without 10 s of media progress; after that the budget starts again.
- **Diagnostics** (the `player: diag` line every 5 s): `fb` is the average JPEG bytes of a shown frame, `dpk` the
  decode time per KB of frame data (ms; content-independent), `vstall` the number and longest gap of more than 60 ms
  between playing steps of av_video (a flash write or an interrupt shows here), `ahead` how far the reader is ahead
  of the clock on the audio track.
- **Tasks and cores**: av_video (priority 3) stays on core 1, above loopTask (1) and the input task (2); av_audio
  (priority 5) is above it. Nothing else of priority 3 or more runs on core 1: net_api and av_net are at 2 on core 0,
  thumbs at 1 on core 0. av_net (TLS, the ring copy, the ADPCM decode) stays on core 0. The UI draws nothing while
  the video owns the panel, but its tick still runs. The watch screen writes the history (the whole store, in
  flash) only at its save points: a pause (200 ms after the key, once the picture is redrawn with the pause icon),
  leaving the screen, another video taking the stream, and the end of the video. Nothing is written during playback;
  the position is kept in RAM meanwhile. A flash write disables the caches on both cores, so the video task stalls
  for the duration (see `vstall`). The JPEG decoder's state is in PSRAM by default; `-DPT_JPEG_INTERNAL=1` moves it
  to internal RAM (an experiment, off by default).
- The SPI DMA interrupts run on core 1 (the panel bus is set up from setup()).
- Underrun: pause the clock, show "buffering", resume at ≥ 0.5 s buffered. Stream end ('E') → ended → autoplay next.
- Pause: stop feeding I2S (output silence or stop the channel). If the connection died while paused, reopen at the
  current position on resume. Seek (±10 s / ±60 s, or typed position): close and reopen with `t=`.
- Audio-only mode (`video=0`): show the thumbnail and title; lower bandwidth; keeps playing while the user browses
  other screens (background play with a mini bar in the status bar). Video mode stops when leaving the player.
- Volume: software gain on PCM (0..100 %, default 60 %), persisted.
- Session expiry (HTTP 410) → call `play?v=` again and continue at the current position.

## 6. Input model

`hal/input` produces `InputEvent{type, key, ch, x, y}` in one queue:
- Trackball: `Up/Down/Left/Right/Click` (repeat-friendly: each detent = one event).
- Keyboard: ASCII characters (`ch`), `Enter`, `Backspace`, `Space`; in raw-matrix mode also the modifier keys
  (`Shift`, `Sym`, `Alt`, `Mic`) as events — port the raw-matrix logic of the Linux driver (cmd `0x03`, 5 columns x 7
  rows; fall back to plain ASCII polling (read 1 byte) when unsupported).
- Touch: `Tap{x,y}` and simple vertical `Swipe`.
Conventions: Click/Enter = OK, Backspace (when no text is being edited) = Back, Up/Down = move, Left/Right = tabs or
seek. Global letter shortcuts on non-text screens: `h` home, `s` or `/` search, `l` library, `p` now playing,
`,` settings. In text fields the `Mic` key (or the on-screen `あ/A` toggle) switches romaji→kana input (`ui/kana`).

## 7. UI

Dark theme like the PWA (`#0f0f0f` background, `#f1f1f1` text, `#aaaaaa` meta, red `#ff0000` accent / progress).
Status bar 16 px. Lists: rows of 80x45 thumbnail + two lines of text (title ellipsized, meta "channel · views · age"),
focused row highlighted; page through with continuation tokens when the focus reaches the end. Japanese UI strings by
default, English selectable (`core/i18n`, keys shared with `m17/app/data/strings.lua` where they exist).

Screens: Wi-Fi setup, server setup (URL + key), Home (chips + feed), Search (text field, kana, suggestions, history),
Results, Watch (player full screen + info page: title, channel, views, likes, description, chapters, related,
comments), Channel (home/videos/playlists tabs), Playlist, Library (history, watch later, subscriptions feed, local
subscriptions list), Settings, Sign-in (device code shown as text + QR), Diagnostics (server `diag`, heap, Wi-Fi RSSI),
Hardware test (keys, trackball, touch, speaker beep, SD).

## 8. Verification

- Firmware builds with zero errors: `python -m platformio run -d tdeck -e tdeck`. Report flash/RAM use.
- Host tests: `tools/native_test.sh` (run in WSL: `wsl -d Ubuntu -u builder -- bash /mnt/c/Users/mizuk/PodTube_PWA/tdeck/tools/native_test.sh`).
- Server: local tests with `tests/devserver.py` + a PTAV checker script; production is touched only by the conductor.
- The board itself is not connected now; anything that needs it is listed as "unverified on hardware".
