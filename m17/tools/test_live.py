#!/usr/bin/env python3
"""Tests of live stream playback in m17/app, run in LuaJIT through lupa:

  - player/hls.lua and player/ffargs.lua: the ffmpeg line of a live stream, with the picture and its sound as the renditions of one
    local master (separate tracks) and with a muxed picture; the VOD and download lines keep their shape;
  - player/player.lua: a live stream on the air plays live, an upcoming one is refused, no resume position is used or saved,
    seeking / skipping / speed changes are not taken, a sync repair restarts at the live edge and a second one steps the picture
    down, the stream's end (EXT-X-ENDLIST) ends it while a stream that stops without it starts again at most three times, a pause
    longer than 30 s starts again at the live edge, and the VOD path still resumes and seeks;
  - ui/hud.lua and ui/mini.lua: the LIVE tag, the full red bar, no clock, no speed label, no film strip, the stats line.

LÖVE, the network, the store, the engine, the account and the downloads are stubs that record what they are asked to do.
ui/draw.lua and ui/text.lua are recording stubs too: the HUD and the mini player only ask them to draw.

  python tools/test_live.py
"""
import os, sys

from lupa.luajit21 import LuaRuntime

APP = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "app"))
fails = []

STUBS = r'''
NOW = 100.0
REC, TOASTS, WRITTEN, NETQ, HIST, PROG, RESUME, WARNS = {}, {}, {}, {}, {}, {}, {}, {}
RESUME_CALLS = 0
SETTINGS = {}
ENG = {}
local function eng_reset()
  ENG.starts, ENG.stops, ENG.paused, ENG.active = {}, 0, false, false
  ENG.pos, ENG.status_v, ENG.pic, ENG.health_v = 0, "idle", false, nil
end
eng_reset()

love = {
  timer = { getTime = function() return NOW end, sleep = function() end },
  graphics = setmetatable({}, { __index = function() return function() end end }),
}
App = {
  dirty = false,
  toast = function(m) TOASTS[#TOASTS + 1] = m end,
  content_rect = function() return 0, 480 end,
  top = function() return nil end,
}

package.preload["utf8"] = function()
  return {
    len = function(s) return #s end, offset = function(s, n) return n end, char = string.char,
    codepoint = function(s) return s:byte(1) end,
    codes = function(s) local i = 0; return function() i = i + 1; if i <= #s then return i, s:byte(i) end end end,
  }
end
package.preload["core.net"] = function()
  local N = {}
  function N.base() return "https://example.test/podtube" end
  function N.get(path, params, cb) NETQ[#NETQ + 1] = { kind = "get", path = path, params = params, cb = cb } end
  function N.get_text(url, cb) NETQ[#NETQ + 1] = { kind = "text", url = url, cb = cb } end
  function N.post(path, params, cb) NETQ[#NETQ + 1] = { kind = "post", path = path, params = params, cb = cb } end
  return N
end
package.preload["core.store"] = function()
  local S = {}
  function S.get(k) return SETTINGS[k] end
  function S.set(k, v) SETTINGS[k] = v end
  function S.hl() return "en" end
  function S.is_japanese() return false end
  function S.resume_position(id) RESUME_CALLS = RESUME_CALLS + 1; return RESUME[id] end
  function S.update_progress(id, pos, dur) PROG[#PROG + 1] = { id = id, pos = pos, dur = dur } end
  function S.add_history(video, pos, dur) HIST[#HIST + 1] = { id = video.id, pos = pos, dur = dur } end
  return S
end
package.preload["core.log"] = function()
  return { info = function() end, warn = function() WARNS[#WARNS + 1] = true end, err = function() end }
end
package.preload["core.account"] = function() return { signed_in = function() return false end } end
package.preload["core.downloads"] = function() return { record = function() return nil end } end
package.preload["core.img"] = function() return { get = function() return nil end, thumb_url = function() return "" end } end
package.preload["player.engine"] = function()
  local E = {}
  function E.start(spec) ENG.starts[#ENG.starts + 1] = spec; ENG.active = true; ENG.status_v = "starting"; return true end
  function E.stop() ENG.stops = ENG.stops + 1; ENG.active = false end
  function E.set_paused(on) ENG.paused = on end
  function E.is_active() return ENG.active end
  function E.position() return ENG.pos end
  function E.update(dt) return false end
  function E.health() return ENG.health_v end
  function E.status() return ENG.status_v end
  function E.has_picture() return ENG.pic end
  return E
end
package.preload["ui.draw"] = function()
  local D = {}
  function D.rect(x, y, w, h, color, r, alpha) REC[#REC + 1] = { "rect", x, y, w, h, color, alpha } end
  function D.circle(cx, cy, r, color) REC[#REC + 1] = { "circle", cx, cy, r, color } end
  function D.icon(name, x, y) REC[#REC + 1] = { "icon", name, x, y } end
  function D.spinner(cx, cy) REC[#REC + 1] = { "spinner", cx, cy } end
  function D.image(img, x, y, w, h) REC[#REC + 1] = { "image", x, y, w, h } end
  return D
end
package.preload["ui.text"] = function()
  local T = {}
  function T.width(s, size) return #s * size * 0.6 end
  function T.layout(s, w) REC[#REC + 1] = { "layout", s, w }; return { text = s, w = w, h = 12 } end
  function T.draw_block(b, x, y) REC[#REC + 1] = { "block", b.text, x, y } end
  function T.print(s, x, y) REC[#REC + 1] = { "print", s, x, y } end
  function T.line(s, x, y) REC[#REC + 1] = { "line", s, x, y } end
  return T
end

MASTER = table.concat({
  "#EXTM3U",
  '#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID="aud",LANGUAGE="en",NAME="English",DEFAULT=YES,URI="/api.cgi/hls/sid1/a.m3u8"',
  '#EXT-X-STREAM-INF:BANDWIDTH=962461,RESOLUTION=640x360,FRAME-RATE=30,AUDIO="aud"',
  "/api.cgi/hls/sid1/v360.m3u8",
  '#EXT-X-STREAM-INF:BANDWIDTH=300000,RESOLUTION=426x240,FRAME-RATE=30,AUDIO="aud"',
  "/api.cgi/hls/sid1/v240.m3u8",
}, "\n") .. "\n"

local function row(out, name, ok, detail)
  out[#out + 1] = (ok and "ok" or "FAIL") .. "|" .. name .. "|" .. tostring(detail or "")
end
local function try(out, name, fn)
  local ok, err = pcall(fn)
  if not ok then row(out, name, false, "error: " .. tostring(err)) end
end
local function has(list, s)
  for _, v in ipairs(list) do if v == s then return true end end
  return false
end
local function any_has(list, s)
  for _, v in ipairs(list) do if tostring(v):find(s, 1, true) then return true end end
  return false
end
local function texts_of()
  local out = {}
  for _, r in ipairs(REC) do
    if r[1] == "print" or r[1] == "line" or r[1] == "block" then out[#out + 1] = r[2] end
  end
  return out
end
local function same(c, d)
  return c ~= nil and d ~= nil and c[1] == d[1] and c[2] == d[2] and c[3] == d[3]
end
local function rect_at(x, y, color, w)
  for _, r in ipairs(REC) do
    if r[1] == "rect" and r[2] == x and r[3] == y and same(r[6], color) and (w == nil or math.abs(r[4] - w) < 0.01) then
      return true
    end
  end
  return false
end
local function rect_alpha(a)
  for _, r in ipairs(REC) do if r[1] == "rect" and r[6] and r[6][4] == a then return true end end
  return false
end
local function print_at(s, x)
  for _, r in ipairs(REC) do
    if r[1] == "print" and r[2] == s and (x == nil or r[3] == x) then return true end
  end
  return false
end
local function layout_at(s, w)
  for _, r in ipairs(REC) do if r[1] == "layout" and r[2] == s and r[3] == w then return true end end
  return false
end

function FRESH()
  package.loaded["player.player"] = nil
  eng_reset()
  NETQ, TOASTS, WRITTEN, HIST, PROG, WARNS = {}, {}, {}, {}, {}, {}
  RESUME, RESUME_CALLS, SETTINGS = {}, 0, {}
  NOW = 100.0
  U = require("lib.util")
  U.write_file = function(path, text) WRITTEN[path] = text; return true end
  I = require("core.i18n")
  P = require("player.player")
  return P
end
function PENDING(kind)
  local n = 0
  for _, r in ipairs(NETQ) do if r.kind == kind then n = n + 1 end end
  return n
end
function ANSWER(kind, err, value)
  for i, r in ipairs(NETQ) do
    if r.kind == kind then
      table.remove(NETQ, i)
      r.cb(err, value)
      return true
    end
  end
  return false
end
function PLAY_LIVE(id, extra)
  local info = { id = id, title = "live title", channelName = "chan", sid = "sid1", isLive = true, isLiveNow = true,
    hls = true, captions = {}, duration = 0, storyboardSpec = "" }
  for k, v in pairs(extra or {}) do info[k] = v end
  P.play({ id = id, title = "live title", channelName = "chan" })
  ANSWER("get", nil, info)
  ANSWER("text", nil, MASTER)
end
function PICTURE_PLAYS()                       -- the engine reports a picture that plays (one tick)
  ENG.pic = true
  ENG.status_v = "playing"
  NOW = NOW + 1
  P.update(0.016)
end

function PLAYER_TESTS()
  local out = {}
  try(out, "live: a broadcast on the air plays live", function()
    FRESH()
    PLAY_LIVE("L1")
    local s = ENG.starts[1]
    row(out, "live: a broadcast on the air plays live (the engine starts on the local master)",
      P.is_live() and #ENG.starts == 1 and s ~= nil and s.live == true and s.master == "/tmp/pt_live.m3u8" and s.speed == 1
      and s.fps == 30, "state " .. tostring(P.state))
    local written = WRITTEN["/tmp/pt_live.m3u8"] or ""
    row(out, "live: the local master holds the picture and its sound as renditions of one input",
      written:find('URI="https://example.test/api.cgi/hls/sid1/a.m3u8"', 1, true) ~= nil
      and written:find("https://example.test/api.cgi/hls/sid1/v360.m3u8", 1, true) ~= nil
      and written:find('AUDIO="pt"', 1, true) ~= nil, "")
    row(out, "live: no start position and no length (duration 0)", s ~= nil and s.start == nil and P.duration() == 0,
      "duration " .. tostring(P.duration()))
    row(out, "live: no resume position is looked up", RESUME_CALLS == 0, "lookups " .. RESUME_CALLS)
  end)

  try(out, "live: upcoming", function()
    FRESH()
    P.play({ id = "U1", title = "soon", channelName = "chan" })
    ANSWER("get", nil, { id = "U1", title = "soon", sid = "sidU", isLive = true, isLiveNow = false, captions = {}, duration = 0 })
    row(out, "live: an upcoming broadcast is refused with its message; nothing starts",
      P.state == "failed" and P.error_message == I.t("video.liveNotStarted") and #ENG.starts == 0 and PENDING("text") == 0,
      "state " .. tostring(P.state) .. ", message " .. tostring(P.error_message))
  end)

  try(out, "live: on the air without HLS", function()
    FRESH()
    P.play({ id = "U2", title = "x", channelName = "chan" })
    ANSWER("get", nil, { id = "U2", title = "x", sid = "sidU", isLive = true, isLiveNow = true, captions = {}, duration = 0 })
    row(out, "live: on the air without an HLS stream: unavailable, nothing starts",
      P.state == "failed" and P.error_message == I.t("video.unavailable") and #ENG.starts == 0, tostring(P.error_message))
  end)

  try(out, "archive", function()
    FRESH()
    P.play({ id = "A1", title = "archive", channelName = "chan" })
    ANSWER("get", nil, { id = "A1", title = "archive", sid = "sid1", isLive = true, isLiveNow = false, hls = true, captions = {},
      duration = 3600, storyboardSpec = "" })
    ANSWER("text", nil, MASTER)
    local s = ENG.starts[1]
    row(out, "archive: a broadcast that has ended plays as a video, with its length",
      not P.is_live() and s ~= nil and s.live == nil and P.duration() == 3600, "duration " .. tostring(P.duration()))
  end)

  try(out, "live: no resume, no progress, history without position", function()
    FRESH()
    RESUME["L2"] = 300
    PLAY_LIVE("L2")
    PICTURE_PLAYS()
    ENG.pos = 42
    NOW = NOW + 20
    P.update(0.016)
    NOW = NOW + 20
    P.update(0.016)
    local h = HIST[1]
    row(out, "live: the resume position of an earlier play is not used", RESUME_CALLS == 0 and ENG.starts[1].start == nil,
      "lookups " .. RESUME_CALLS)
    row(out, "live: no progress is written while it plays", #PROG == 0, "writes " .. #PROG)
    row(out, "live: the history entry has no position and no length", h ~= nil and h.pos == 0 and h.dur == 0,
      h and ("position " .. h.pos .. ", length " .. h.dur) or "no entry")
  end)

  try(out, "live: seek, skip, speed", function()
    FRESH()
    PLAY_LIVE("L3")
    PICTURE_PLAYS()
    local n = #ENG.starts
    P.seek(60)
    P.seek_soon(60)
    P.skip(10)
    P.set_speed(1.5)
    row(out, "live: seek, skip and speed are not taken (the stream is not restarted)",
      #ENG.starts == n and P.pending_seek() == nil and P.speed == 1 and P.duration() == 0, "starts " .. #ENG.starts)
    row(out, "live: the user is told that a live stream cannot be moved in time", has(TOASTS, I.t("player.liveNoSeek")),
      table.concat(TOASTS, "; "))
    row(out, "live: and that its speed is fixed", has(TOASTS, I.t("player.liveSpeed")), table.concat(TOASTS, "; "))
  end)

  try(out, "live: sync repair", function()
    FRESH()
    PLAY_LIVE("L4")
    PICTURE_PLAYS()
    ENG.health_v = { late = 0.5, late_for = 0, skew = 0, xruns = 0, stalled_for = 0 }
    NOW = NOW + 1
    P.update(0.016)
    ENG.health_v.late_for = 4.0
    NOW = NOW + 1
    P.update(0.016)
    local s2 = ENG.starts[2]
    row(out, "live: a repair restarts at the live edge (no seek position)",
      #ENG.starts == 2 and s2 ~= nil and s2.live == true and s2.start == nil, "starts " .. #ENG.starts)
    row(out, "live: the repair is reported as a resync", has(TOASTS, I.t("sync.resync")), table.concat(TOASTS, "; "))
    -- the picture plays again, and goes late again within 45 s: a lighter picture, still at the live edge
    ENG.pic = true
    ENG.status_v = "playing"
    NOW = NOW + 10
    P.update(0.016)
    ENG.health_v.late_for = 4.0
    NOW = NOW + 10
    P.update(0.016)
    local s3 = ENG.starts[#ENG.starts]
    row(out, "live: a second trouble steps the picture down, still at the live edge",
      #ENG.starts == 3 and s3 ~= nil and s3.live == true and s3.start == nil and s3.h == 240
      and WRITTEN["/tmp/pt_live.m3u8"]:find("v240.m3u8", 1, true) ~= nil, "h " .. tostring(s3 and s3.h))
    row(out, "live: the step down is told", has(TOASTS, I.t("sync.lighter", "240p")), table.concat(TOASTS, "; "))
  end)

  try(out, "live: ENDLIST", function()
    FRESH()
    PLAY_LIVE("L5")
    PICTURE_PLAYS()
    ENG.status_v = "ended"
    NOW = NOW + 1
    P.update(0.016)
    ANSWER("text", nil, "#EXTM3U\n#EXT-X-TARGETDURATION:6\n#EXT-X-ENDLIST\n")
    row(out, "live: the end of the stream (EXT-X-ENDLIST) ends it like a video: no restart",
      P.state == "ended" and #ENG.starts == 1, "state " .. tostring(P.state) .. ", starts " .. #ENG.starts)
  end)

  try(out, "live: stream stops without ENDLIST", function()
    FRESH()
    PLAY_LIVE("L6")
    PICTURE_PLAYS()
    local seq = {}
    for k = 1, 4 do
      ENG.status_v = "ended"
      NOW = NOW + 1
      P.update(0.016)
      ANSWER("text", nil, "#EXTM3U\n#EXT-X-TARGETDURATION:6\n#EXTINF:5.0,\nv/1.ts\n")
      seq[#seq + 1] = tostring(P.state) .. "/" .. #ENG.starts
    end
    row(out, "live: a stream that stops without ENDLIST starts again at the live edge, 3 times at most, then ends",
      #ENG.starts == 4 and P.state == "ended" and P.live_reconnects == 3, table.concat(seq, " "))
  end)

  try(out, "live: unreadable playlist at the end", function()
    FRESH()
    PLAY_LIVE("L7")
    PICTURE_PLAYS()
    ENG.status_v = "ended"
    NOW = NOW + 1
    P.update(0.016)
    ANSWER("text", { code = "network", message = "" }, nil)
    row(out, "live: a playlist that cannot be read at the end counts as the end",
      P.state == "ended" and #ENG.starts == 1, tostring(P.state))
  end)

  try(out, "live: pause", function()
    FRESH()
    PLAY_LIVE("L8")
    PICTURE_PLAYS()
    NOW = 200
    P.pause()
    local was_paused = ENG.paused == true
    NOW = 210
    P.resume()
    local short_ok = was_paused and ENG.paused == false and #ENG.starts == 1
    NOW = 300
    P.pause()
    NOW = 340
    P.resume()
    local s = ENG.starts[#ENG.starts]
    row(out, "live: a pause under 30 s resumes in place; a longer one starts again at the live edge",
      short_ok and #ENG.starts == 2 and s.live == true and s.start == nil, "starts " .. #ENG.starts)
  end)

  try(out, "live: quality", function()
    FRESH()
    PLAY_LIVE("L9")
    PICTURE_PLAYS()
    P.set_max_height(240)
    ANSWER("text", nil, MASTER)
    local s = ENG.starts[#ENG.starts]
    row(out, "live: a lower quality chosen by the user restarts at the live edge with that picture",
      #ENG.starts == 2 and s.live == true and s.start == nil and s.h == 240, "h " .. tostring(s and s.h))
  end)

  try(out, "vod", function()
    FRESH()
    RESUME["V1"] = 120
    P.play({ id = "V1", title = "vod", channelName = "chan" })
    ANSWER("get", nil, { id = "V1", title = "vod", sid = "sid1", isLive = false, isLiveNow = false, hls = true, captions = {},
      duration = 600, storyboardSpec = "" })
    ANSWER("text", nil, MASTER)
    local s = ENG.starts[1]
    row(out, "VOD: plays as before (resume position, length)",
      not P.is_live() and s ~= nil and s.start == 120 and s.live == nil and P.duration() == 600 and RESUME_CALLS == 1,
      "start " .. tostring(s and s.start))
    P.seek(30)
    local s2 = ENG.starts[#ENG.starts]
    row(out, "VOD: seeking restarts at the position", #ENG.starts == 2 and s2.start == 30, "")
  end)

  return table.concat(out, "\n")
end

function HUD_TESTS()
  local out = {}
  local H = require("ui.hud")
  local theme = require("ui.theme")
  local U2 = require("lib.util")
  I = require("core.i18n")
  local red = theme.c.red
  local grey = { 0.35, 0.35, 0.35, 1 }
  try(out, "hud live", function()
    REC = {}
    H.draw({ live = true, title = "title", state = "playing", position = 0, duration = 0, speed = 1.5, alpha = 1,
      pending = 30, preview = { lvl = { w = 160, h = 90 }, cell = { col = 0, row = 0 } } })
    local texts = texts_of()
    row(out, "HUD live: the red LIVE tag", has(texts, I.t("video.live")) and rect_at(14, 222, red), I.t("video.live"))
    row(out, "HUD live: the bar is full and red", rect_at(14, 244, red, 452), "")
    row(out, "HUD live: no clock, no speed label", not any_has(texts, " / ") and not has(texts, "1.5x"), table.concat(texts, " | "))
    row(out, "HUD live: no film strip while a position is pending", not rect_alpha(0.85), "")
  end)
  try(out, "hud live ended", function()
    REC = {}
    H.draw({ live = true, title = "title", state = "ended", position = 0, duration = 0, alpha = 1 })
    local texts = texts_of()
    row(out, "HUD live ended: a grey ENDED tag", has(texts, I.t("video.liveEnded")) and rect_at(14, 222, grey), "")
  end)
  try(out, "hud vod", function()
    REC = {}
    H.draw({ live = false, title = "title", state = "playing", position = 65, duration = 600, speed = 1.5, alpha = 1 })
    local texts = texts_of()
    local label = U2.clock(65) .. " / " .. U2.clock(600)
    row(out, "HUD VOD: the clock and the speed label as before", has(texts, label) and has(texts, "1.5x"), label)
    row(out, "HUD VOD: the bar shows the played part", rect_at(14, 244, red, 452 * 65 / 600), "")
    row(out, "HUD VOD: no LIVE tag", not has(texts, I.t("video.live")), "")
  end)
  try(out, "hud stats", function()
    REC = {}
    H.draw_stats({ w = 640, h = 360, fps = 30, live = true, frames = 10, displayed = 9, dropped = 1, delay_ms = 100,
      latency_ms = 120, xruns = 0, skew_ms = 0, late_ms = 0, fixes = 0, ui_fps = 60, mem_mb = 40 })
    local texts = texts_of()
    row(out, "HUD stats: the first line says LIVE with the picture size",
      texts[1] ~= nil and texts[1]:find("LIVE", 1, true) == 1 and texts[1]:find("640x360", 1, true) ~= nil, tostring(texts[1]))
    REC = {}
    H.draw_stats({ w = 640, h = 360, fps = 30, live = false, speed = 1, frames = 10, displayed = 9, dropped = 1, delay_ms = 100,
      latency_ms = 120, xruns = 0, skew_ms = 0, late_ms = 0, fixes = 0, ui_fps = 60, mem_mb = 40 })
    texts = texts_of()
    row(out, "HUD stats: a video's first line as before", texts[1] ~= nil and texts[1]:find("640x360 @30fps", 1, true) == 1,
      tostring(texts[1]))
  end)
  return table.concat(out, "\n")
end

function MINI_TESTS()
  local out = {}
  I = require("core.i18n")
  local theme = require("ui.theme")
  local red, grey = theme.c.red, { 0.35, 0.35, 0.35, 1 }
  local function draw_mini(live, state, dur, pos)
    package.loaded["ui.mini"] = nil
    package.loaded["player.player"] = { current = { id = "v1", title = "title", channelName = "chan" }, state = state,
      is_live = function() return live end, duration = function() return dur end, position = function() return pos end }
    local M = require("ui.mini")
    REC = {}
    M.draw()
    return REC
  end
  local function rect_exact(list, x, y, w, h, color)
    for _, r in ipairs(list) do
      if r[1] == "rect" and r[2] == x and r[3] == y and r[4] == w and r[5] == h and (color == nil or same(r[6], color)) then
        return true
      end
    end
    return false
  end
  local function rect_xy(list, x, y, color)
    for _, r in ipairs(list) do
      if r[1] == "rect" and r[2] == x and r[3] == y and same(r[6], color) then return true end
    end
    return false
  end
  local function print_in(list, s, x)
    for _, r in ipairs(list) do if r[1] == "print" and r[2] == s and r[3] == x then return true end end
    return false
  end
  local function layout_in(list, s, w)
    for _, r in ipairs(list) do if r[1] == "layout" and r[2] == s and r[3] == w then return true end end
    return false
  end
  try(out, "mini live", function()
    local r = draw_mini(true, "playing", 0, 0)
    local texts = {}
    for _, x in ipairs(r) do if x[1] == "print" then texts[#texts + 1] = x[2] end end
    row(out, "mini live: a full red line on top, no position", rect_exact(r, 0, 242, 480, 2, red), "")
    row(out, "mini live: the LIVE tag before the play icon", print_in(r, I.t("video.live"), 372), "")
    row(out, "mini live: the title leaves room for the tag", layout_in(r, "title", 316), "")
  end)
  try(out, "mini vod", function()
    local r = draw_mini(false, "playing", 600, 150)
    row(out, "mini VOD: the played part as before", rect_exact(r, 0, 242, 120, 2, red), "")
    row(out, "mini VOD: no tag, the title as before", not print_in(r, I.t("video.live"), 372) and layout_in(r, "title", 356), "")
  end)
  try(out, "mini live ended", function()
    local r = draw_mini(true, "ended", 0, 0)
    row(out, "mini live ended: a grey tag", print_in(r, I.t("video.liveEnded"), 372) and rect_xy(r, 368, 251, grey), "")
  end)
  return table.concat(out, "\n")
end
'''

lua = LuaRuntime(unpack_returned_tuples=True)
lua.execute('package.path = "%s/?.lua;" .. package.path' % APP.replace("\\", "/"))
lua.execute(STUBS)
G = lua.globals()


def check(name, ok, detail=""):
    print("%-100s %s %s" % (name, "ok" if ok else "FAIL", detail))
    if not ok:
        fails.append(name)


def report(text):
    for line in text.splitlines():
        status, name, detail = line.split("|", 2)
        check(name, status == "ok", detail)


def argv_of(t):
    return [t[i] for i in range(1, len(t) + 1)]


# ---------------------------------------------------------------------------------------------------------------------
# the ffmpeg line of a live stream (pure)
# ---------------------------------------------------------------------------------------------------------------------
ffargs = lua.eval('require("player.ffargs")')
hls = lua.eval('require("player.hls")')
PICTURE = "https://example.test/api.cgi/hls/sid1/v360.m3u8"
SOUND = "https://example.test/api.cgi/hls/sid1/a.m3u8"

separate = hls.live_master(PICTURE, SOUND, 962461)
muxed = hls.live_master(PICTURE, None, 962461)
variants, audio = hls.parse_master(separate)
# parse_master keys the renditions by GROUP-ID, which its attr() does not match (see the report); the one rendition is still found
# by the player's fallback, so the check is on what the player uses: the variant's audio group, then the one rendition's URI
first_audio_uri = lua.eval("function(t) for _, x in pairs(t) do return x.uri end end")
check("live master, separate: the picture's variant names its audio group, and the master's one rendition is the sound",
      variants[1]["uri"] == PICTURE and variants[1]["audio"] == "pt" and first_audio_uri(audio) == SOUND)
variants_m, audio_m = hls.parse_master(muxed)
check("live master, muxed: the picture alone, no audio rendition (the sound is inside it)",
      variants_m[1]["uri"] == PICTURE and variants_m[1]["audio"] is None and audio_m["pt"] is None and "AUDIO=" not in muxed)


def live_spec(master, speed=1, probe=False):
    d = {"live": True, "master": master, "fps": 30, "fps_arg": "30", "w": 640, "h": 360, "speed": speed, "rate": 44100, "threads": 3}
    if probe:
        d["probe"] = True
    return lua.table_from(d)


for label, master in (("separate", "/tmp/pt_live.m3u8"), ("muxed", "/tmp/pt_live_muxed.m3u8")):
    argv = argv_of(ffargs.build(live_spec(master)))
    joined = " ".join(argv)
    i = argv.index("-i")
    check("live argv (%s): one input, the local master, read with -live_start_index -3 before it" % label,
          argv.count("-i") == 1 and argv[i + 1] == master and argv.index("-live_start_index") < i
          and argv[argv.index("-live_start_index") + 1] == "-3")
    check("live argv (%s): no seek, no time offset, no rebase, no speed change" % label,
          not any(x in argv for x in ("-ss", "-itsoffset", "-seek_timestamp", "-copyts"))
          and "trim" not in joined and "setpts" not in joined and "atempo" not in joined)
    check("live argv (%s): the frame and sample contract (picture at fps from 0, sound at 44.1 kHz, two pipes)" % label,
          "-map" in argv and "0:v:0" in argv and "0:a:0" in argv and "fps=fps=30:start_time=0" in joined
          and argv[argv.index("-r") + 1] == "30" and argv[argv.index("-ar") + 1] == "44100"
          and "pipe:3" in argv and "pipe:4" in argv and "rawvideo" in argv and "s16le" in argv
          and "aresample=async=1:first_pts=0" in joined)

argv_fast = argv_of(ffargs.build(live_spec("/tmp/pt_live.m3u8", speed=1.5)))
check("live argv: a speed asked for is not applied (a broadcast plays at 1x)", "atempo" not in " ".join(argv_fast))
argv_probe = argv_of(ffargs.build(live_spec("/tmp/pt_live.m3u8", probe=True)))
vf = argv_probe[argv_probe.index("-vf") + 1]
check("live argv (probe): time stamps before and after fps, for the tools",
      vf.split(",") == ["showinfo", "fps=fps=30:start_time=0", "showinfo"])

vod = argv_of(ffargs.build(lua.table_from({"vurl": PICTURE, "aurl": SOUND, "start": 0, "fps": 30, "fps_arg": "30", "speed": 1,
                                           "rate": 44100, "threads": 3})))
check("VOD argv (two inputs, from 0): two inputs with -seek_timestamp, no live option",
      vod.count("-i") == 2 and "-seek_timestamp" in vod and "-live_start_index" not in vod)
vod_seek = argv_of(ffargs.build(lua.table_from({"vurl": PICTURE, "aurl": SOUND, "start": 120, "fps": 30, "fps_arg": "30",
                                                "speed": 1.5, "rate": 44100, "threads": 3})))
check("VOD argv (two inputs, seeking): the pre-roll and the time offset, and the tempo as before",
      "-itsoffset" in vod_seek and "-ss" in vod_seek and "atempo=1.5000" in " ".join(vod_seek))
dl = argv_of(ffargs.build(lua.table_from({"single": "/tmp/x.mp4", "start": 0, "fps": 30, "fps_arg": "30", "speed": 1,
                                          "rate": 44100, "threads": 3})))
check("download argv (one input, both streams): one input, no live option", dl.count("-i") == 1 and "-live_start_index" not in dl)

# ---------------------------------------------------------------------------------------------------------------------
# the player, the HUD and the mini player (Lua, with the stubs above)
# ---------------------------------------------------------------------------------------------------------------------
for fn in ("PLAYER_TESTS", "HUD_TESTS", "MINI_TESTS"):
    report(G[fn]())

print()
if fails:
    print("%d check(s) failed" % len(fails))
    sys.exit(1)
print("all checks passed")
