#!/usr/bin/env python3
"""Tests of the screens ported from the PWA: the Shorts layout and buttons (screens/shorts.lua),
the channel's Live tab (screens/channel.lua) and the account's own history (screens/library.lua).

The screens are the Lua files of the device, run under LuaJIT (lupa) with LÖVE, the player, the image cache and the network
replaced by stubs.  The network answers are canned responses captured from the PWA's dev server (tests/devserver.py, which
answers with the server's parsed YouTube data) and trimmed to the fields the screens read (the continuation tokens are shortened).  Every scenario runs
in its own Lua state with a fresh store.

  python tools/test_screens_port.py
"""
import json
import os
import sys

from lupa.luajit21 import LuaRuntime

APP = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "app"))

# canned answers (captured from the dev server, trimmed)
FIXTURES = r'''{"chan":{"id":"UCGCZAYq5Xxojl_tSXcVJhiQ","name":"ANNnewsCH","avatar":"https://yt3.googleusercontent.com/YNCCp1NNe4z2aL7Iv82YHL8qKYmU6uOSn8NKep4qKRBK_E2XJCF5evjR","handle":"@ANNnewsCH","subscribers":"チャンネル登録者数 511万人","videoCount":"14万 本の動画","tabs":[{"title":"ホーム","params":"EghmZWF0dXJlZPIGBAoCMgA%3D"},{"title":"動画","params":"EgZ2aWRlb3PyBgQKAjoA"},{"title":"再生リスト","params":"EglwbGF5bGlzdHPyBgoKCEIGCgIQaCIA"},{"title":"概要","params":"EgVhYm91dPIGBAoCEgA%3D"}]},"live_page":{"items":[{"type":"video","video":{"id":"7vwB1RtoRkA","title":"【ライブ】12/8 朝ニュースまとめ 最新情報を厳選してお届け ANN/テレ朝【LIVE】","channelName":"","channelId":"","channelAvatar":"","thumbnail":"https://i.ytimg.com/vi/7vwB1RtoRkA/hq720.jpg","duration":"","views":"3 人が待機中","published":"2026/12/07 12:00 に公開予定","isLive":false,"isUpcoming":true,"isShort":false}},{"type":"video","video":{"id":"UBmR9Qe70jA","title":"【ライブ】12/7 深夜ニュースまとめ 最新情報を厳選してお届け ANN/テレ朝【LIVE】","channelName":"","channelId":"","channelAvatar":"","thumbnail":"https://i.ytimg.com/vi/UBmR9Qe70jA/hq720.jpg","duration":"","views":"","published":"2026/12/07 7:00 に公開予定","isLive":false,"isUpcoming":true,"isShort":false}},{"type":"video","video":{"id":"4mi_O16qlAA","title":"【ライブ】12/7 夜ニュースまとめ 最新情報を厳選してお届け ANN/テレ朝【LIVE】","channelName":"","channelId":"","channelAvatar":"","thumbnail":"https://i.ytimg.com/vi/4mi_O16qlAA/hq720.jpg","duration":"","views":"","published":"2026/12/07 1:00 に公開予定","isLive":false,"isUpcoming":true,"isShort":false}}],"continuation":"CONT_LIVE_1"},"live_page2":{"items":[{"type":"video","video":{"id":"IZqtVorrqdQ","title":"【国会ライブ】衆議院 文部科学委員会｜関大臣の政治資金パーティー問題については【LIVE】(2026年12月4日) ANN/テレ朝","channelName":"","channelId":"","channelAvatar":"","thumbnail":"https://i.ytimg.com/vi/IZqtVorrqdQ/hq720.jpg","duration":"3:03:26","views":"2.1万回視聴","published":"1 日前 に配信済み","isLive":false,"isUpcoming":false,"isShort":false}},{"type":"video","video":{"id":"sqV_rDU-a5k","title":"【ライブ】12/4 朝ニュースまとめ 最新情報を厳選してお届け ANN/テレ朝【LIVE】","channelName":"","channelId":"","channelAvatar":"","thumbnail":"https://i.ytimg.com/vi/sqV_rDU-a5k/hq720.jpg","duration":"5:00:45","views":"5.7万回視聴","published":"1 日前 に配信済み","isLive":false,"isUpcoming":false,"isShort":false}}],"continuation":null},"reel":{"video":{"id":"qiXMm-nP6bs","title":"WILD Broken Chair Prank! 🤯 #shorts","channelName":"@zutigang","channelId":"UCNBTflmnht6ZMRNCDNilw9g","channelAvatar":"https://yt3.ggpht.com/ytc/AIdro_nCwBqaWZa1O1iNw4B22rSQizGVCh0Bcdm1uo9s_lyNnt4=s48-c-k-c0x00ffffff-no-rj","published":"4 年前"},"likes":"1069万","comments":"6.2万"},"reelseq":["goSIBRIqhS0","AcOgFY71o1w","Hf7GJxZNo3c","ihm_CN3N32I"],"watch":{"videoId":"qiXMm-nP6bs","title":"WILD Broken Chair Prank! 🤯 #shorts","commentsToken":"Eg0SC3FpWE1tLW5QNmJzGAYyGCIUIgtxaVhNbS1uUDZiczAAeALwAwEwAQ%3D%3D","commentCount":"6.2万","commentSortTokens":[{"title":"人気順","token":"Eg0SC3FpWE1tLW5QNmJzGAYyOyIUIgtxaVhNbS1uUDZiczAAeALwAwEwAUIhZW5nYWdlbWVudC1wYW5lbC1jb21tZW50cy1zZWN0aW9u"},{"title":"新しい順","token":"Eg0SC3FpWE1tLW5QNmJzGAYyOyIUIgtxaVhNbS1uUDZiczABeALwAwEwAUIhZW5nYWdlbWVudC1wYW5lbC1jb21tZW50cy1zZWN0aW9u"}],"channel":{"id":"UCNBTflmnht6ZMRNCDNilw9g","name":"ZutiGang"}}}'''

SETUP = r'''
package.path = APP_DIR .. "/?.lua;" .. package.path
JSON = require("lib.json")
FX = JSON.decode(FIXTURES_JSON)
RESULTS = {}
function check(name, ok, detail)
  RESULTS[#RESULTS + 1] = { name = name, ok = ok and true or false, detail = tostring(detail or "") }
end
function results_json() return JSON.encode(RESULTS) end

-- LÖVE's utf8 module (LuaJIT has none): characters are decoded by their lead byte
package.preload["utf8"] = function()
  local u = {}
  local function starts(s)
    local out, i = {}, 1
    while i <= #s do
      out[#out + 1] = i
      local b = s:byte(i)
      i = i + (b < 0x80 and 1 or b < 0xE0 and 2 or b < 0xF0 and 3 or 4)
    end
    return out
  end
  function u.codepoint(s, i)
    i = i or 1
    local b = s:byte(i)
    if b < 0x80 then return b end
    if b < 0xE0 then return (b - 0xC0) * 64 + (s:byte(i + 1) - 0x80) end
    if b < 0xF0 then return (b - 0xE0) * 4096 + (s:byte(i + 1) - 0x80) * 64 + (s:byte(i + 2) - 0x80) end
    return (b - 0xF0) * 262144 + (s:byte(i + 1) - 0x80) * 4096 + (s:byte(i + 2) - 0x80) * 64 + (s:byte(i + 3) - 0x80)
  end
  function u.codes(s)
    local st, k = starts(s), 0
    return function()
      k = k + 1
      local i = st[k]
      if i then return i, u.codepoint(s, i) end
    end
  end
  function u.len(s) return #starts(s) end
  function u.char(...)
    local out = {}
    for k = 1, select("#", ...) do
      local cp = select(k, ...)
      if cp < 0x80 then out[#out + 1] = string.char(cp)
      elseif cp < 0x800 then out[#out + 1] = string.char(0xC0 + math.floor(cp / 64), 0x80 + cp % 64)
      elseif cp < 0x10000 then out[#out + 1] = string.char(0xE0 + math.floor(cp / 4096), 0x80 + math.floor(cp / 64) % 64, 0x80 + cp % 64)
      else out[#out + 1] = string.char(0xF0 + math.floor(cp / 262144), 0x80 + math.floor(cp / 4096) % 64, 0x80 + math.floor(cp / 64) % 64, 0x80 + cp % 64) end
    end
    return table.concat(out)
  end
  function u.offset(s, n, i)
    local st = starts(s)
    if n < 0 then n = #st + 1 + n end
    if n == #st + 1 then return #s + 1 end
    return st[n]
  end
  return u
end
utf8 = require("utf8")

-- LÖVE: the drawing calls do nothing; fonts measure a glyph as 0.9 of the size
NOW = 1000
local noop = function() end
local function new_font(size)
  local f = {}
  function f.getWidth(_, s) return utf8.len(tostring(s)) * size * 0.9 end
  function f.getHeight() return size * 1.3 end
  function f.getWrap(_, s, w)
    local per = math.max(1, math.floor(w / (size * 0.9)))
    local chars = {}
    for _, cp in utf8.codes(s) do chars[#chars + 1] = utf8.char(cp) end
    local lines = {}
    for i = 1, #chars, per do lines[#lines + 1] = table.concat(chars, "", i, math.min(#chars, i + per - 1)) end
    return w, lines
  end
  function f.hasGlyphs() return true end
  function f.setFilter() end
  return f
end
local G = setmetatable({}, { __index = function() return noop end })
G.newFont = function(_, size) return new_font(size) end
G.newText = function()
  local t = { lines = 0 }
  function t.add(self) self.lines = self.lines + 1 end
  function t.getWidth() return 0 end
  return t
end
G.newShader = function() return { send = noop } end
local ICON_ATLAS = { setFilter = noop, getWidth = function() return 1024 end, getHeight = function() return 1024 end }
G.newImage = function() return ICON_ATLAS end
G.newQuad = function() return {} end
love = {
  graphics = G,
  timer = { getTime = function() return NOW end, getDelta = function() return 1 / 60 end },
  filesystem = { getSaveDirectory = function() return SAVEDIR end, createDirectory = noop, newFileData = function() return {} end },
  event = { quit = noop },
  thread = { newThread = function() return { start = noop } end, getChannel = function() return { push = noop, pop = function() return nil end } end },
  data = { hash = function() return string.rep("0", 32) end },
}

-- the app shell (core/app.lua): the screen stack, pushes and pops with their enter / suspend / leave / resume calls
App = { dirty = false, stack = {}, pushes = {}, pops = 0, sheets = {}, toasts = {}, search_opened = 0 }
function App.top() return App.stack[#App.stack] end
function App.content_rect()
  if #App.stack <= 1 then return 38, 442 end
  return 0, 480
end
function App.bottom_inset() return 0 end
function App.push(s)
  local old = App.top()
  if old and old.suspend then old:suspend() end
  App.stack[#App.stack + 1] = s
  App.pushes[#App.pushes + 1] = s
  if s.enter then s:enter() end
  App.dirty = true
  return s
end
function App.pop()
  if #App.stack <= 1 then return false end
  local s = table.remove(App.stack)
  if s.leave then s:leave() end
  local t = App.top()
  if t and t.resume then t:resume() end
  App.pops = App.pops + 1
  App.dirty = true
  return true
end
function App.toast(msg)
  App.toast_msg = tostring(msg)
  App.toasts[#App.toasts + 1] = App.toast_msg
end
function App.open_sheet(o) App.sheet = o; App.sheets[#App.sheets + 1] = o; App.dirty = true; return o end
function App.open_search() App.search_opened = App.search_opened + 1 end
function App.update(dt)
  local top = App.top()
  if top and top.update then top:update(dt) end
end

-- the network: requests wait until a test answers them
package.preload["core.net"] = function()
  local Net = { reqs = {} }
  local function add(method, route, a, cb, opts)
    local r = { method = method, route = route, cb = cb, opts = opts or {}, done = false }
    if method == "GET" then r.params = a else r.body = a end
    Net.reqs[#Net.reqs + 1] = r
    return #Net.reqs
  end
  function Net.get(route, params, cb, opts) return add("GET", route, params, cb, opts) end
  function Net.post(route, body, cb, opts) return add("POST", route, body, cb, opts) end
  function Net.cancel() end
  function Net.configured() return true end
  function Net.base() return "http://dev" end
  function Net.open(route)
    for _, r in ipairs(Net.reqs) do
      if not r.done and (route == nil or r.route == route) then return r end
    end
  end
  function Net.answer(r, err, data)
    r.done = true
    r.cb(err, data)
  end
  return Net
end
NET = require("core.net")

package.preload["core.log"] = function() return { info = noop, warn = noop, err = noop } end
package.preload["core.img"] = function()
  local Img = { pictures = {} }
  function Img.get(url)
    if not url or url == "" then return nil end
    return Img.pictures[url]
  end
  function Img.avatar_url(u, px)
    if not u or u == "" then return nil end
    px = px or 64
    local s, n = u:gsub("=s%d+[%-%w]*", "=s" .. px .. "-c-k-c0x00ffffff-no-rj", 1)
    if n == 0 and u:find("yt3.ggpht.com", 1, true) and not u:find("=", 1, true) then s = u .. "=s" .. px .. "-c-k-c0x00ffffff-no-rj" end
    return s
  end
  function Img.thumb_url(video)
    if video.id and #video.id == 11 then return "https://i.ytimg.com/vi/" .. video.id .. "/mqdefault.jpg" end
    return video.thumbnail
  end
  function Img.begin_frame() end
  return Img
end
package.preload["player.player"] = function()
  local P = { state = "idle", current = nil, error_message = nil, loops = false, no_history = false, pos = 0, dur = 0, log = {} }
  function P.play(v) P.current = v; P.state = "playing"; P.log[#P.log + 1] = "play:" .. v.id end
  function P.toggle() P.state = P.state == "paused" and "playing" or "paused"; P.log[#P.log + 1] = "toggle" end
  function P.retry() P.log[#P.log + 1] = "retry" end
  function P.stop() P.state = "idle"; P.log[#P.log + 1] = "stop" end
  function P.duration() return P.dur end
  function P.position() return P.pos end
  function P.update_metadata(v) P.log[#P.log + 1] = "meta:" .. v.id end
  return P
end
package.preload["player.engine"] = function()
  local E = { picture = nil }          -- { w, h } of the picture while one is shown
  function E.draw(x, y, w, h)
    local p = E.picture
    if not p then return nil end
    local s = math.min(w / p.w, h / p.h)
    local dw, dh = p.w * s, p.h * s
    return x + (w - dw) / 2, y + (h - dh) / 2, dw, dh
  end
  return E
end
package.preload["screens.watch"] = function()
  return { new = function(v, opts) return { name = "watch", video = v, opts = opts } end }
end
package.preload["core.downloads"] = function()
  return { record = function() return nil end, is_downloading = function() return false end,
    records = function() return {} end, pending_count = function() return 0 end }
end

store = require("core.store")
store.init()
I = require("core.i18n")
P = require("player.player")
E = require("player.engine")
IMG = require("core.img")

-- helpers ------------------------------------------------------------------------------------------------------------
function auth_token()
  return { accessToken = "token", refreshToken = "refresh", expiresAt = os.time() + 3600 }
end
--- answers the oldest request of `route` that is still waiting
function reply(route, data, err)
  local r = NET.open(route)
  if not r then error("no request waiting for " .. route, 2) end
  -- every answer is a fresh copy, as the server's answer is a fresh decode for each request (the screens add tabs to it)
  if type(data) == "table" then data = JSON.decode(JSON.encode(data)) end
  NET.answer(r, err, data)
  return r
end
function last_req(route)
  for i = #NET.reqs, 1, -1 do
    if NET.reqs[i].route == route then return NET.reqs[i] end
  end
end
function count_req(route)
  local n = 0
  for _, r in ipairs(NET.reqs) do if r.route == route then n = n + 1 end end
  return n
end
--- what the drawing calls of fn were (icons, rectangles, circles, texts): the calls still draw
function capture(fn)
  local D, T = require("ui.draw"), require("ui.text")
  local log = { icon = {}, rect = {}, circle = {}, print = {}, line = {}, layout = {} }
  local saved = {}
  local function hook(tbl, key, bucket, pick)
    saved[#saved + 1] = { tbl, key, tbl[key] }
    local orig = tbl[key]
    tbl[key] = function(...)
      bucket[#bucket + 1] = pick(...)
      return orig(...)
    end
  end
  hook(D, "icon", log.icon, function(name, x, y, size, color) return { name = name, x = x, y = y, size = size } end)
  hook(D, "rect", log.rect, function(x, y, w, h, color, r, alpha) return { x = x, y = y, w = w, h = h, alpha = alpha or 1 } end)
  hook(D, "circle", log.circle, function(cx, cy, r) return { cx = cx, cy = cy, r = r } end)
  hook(T, "print", log.print, function(s, x, y) return { s = s, x = x, y = y } end)
  hook(T, "line", log.line, function(s, x, y, w) return { s = s, x = x, y = y, w = w } end)
  hook(T, "layout", log.layout, function(s, w) return { s = s, w = w } end)
  local ok, err = pcall(fn)
  for i = #saved, 1, -1 do saved[i][1][saved[i][2]] = saved[i][3] end
  if not ok then error(err, 0) end
  return log
end
function has(list, field, value)
  for _, e in ipairs(list) do if e[field] == value then return true end end
  return false
end
function bare(id)
  return { id = id, title = "", channelName = "", channelId = "", channelAvatar = "", thumbnail = "", duration = "", views = "", published = "",
    isLive = false, isUpcoming = false, isShort = true }
end
function short_screen(ids, index)
  local Shorts = require("screens.shorts")
  local s = Shorts.new()
  s.videos = {}
  for i, id in ipairs(ids) do s.videos[i] = bare(id) end
  s.index = index or 1
  s.seeded = true
  s.state = "ready"
  App.stack = { s }
  return s
end
function discs_in_screen(log)
  local ok = true
  for _, d in ipairs(log.circle) do
    if d.r == 18 and (d.cx - 18 < 0 or d.cx + 18 > 480 or d.cy - 18 < 0 or d.cy + 18 > 272) then ok = false end
  end
  return ok
end
function discs(log)
  local n = 0
  for _, d in ipairs(log.circle) do if d.r == 18 then n = n + 1 end end
  return n
end
function icon_names(log)
  local names = {}
  for _, e in ipairs(log.icon) do names[e.name] = true end
  return names
end
function tab_titles(ch)
  local out = {}
  for i, t in ipairs(ch.info and ch.info.tabs or {}) do out[i] = t.title end
  return table.concat(out, "|")
end
function live_tab_count(ch)
  local n = 0
  for _, t in ipairs(ch.info and ch.info.tabs or {}) do
    local p = (t.params or ""):gsub("%%(%x%x)", function(h) return string.char(tonumber(h, 16)) end)
    if p == "EgdzdHJlYW1z8gYECgJ6AA==" then n = n + 1 end
  end
  return n
end

local SID, SID2, SID3 = "qiXMm-nP6bs", "goSIBRIqhS0", "AcOgFY71o1w"
local CH = "UCGCZAYq5Xxojl_tSXcVJhiQ"
local LIVE_P = "EgdzdHJlYW1z8gYECgJ6AA=="
local function live_answer() return { present = true, page = FX.live_page } end
local function absent_answer() return { present = false, page = { items = {} } } end

-- Shorts -------------------------------------------------------------------------------------------------------------
function sc_shorts_like_and_dislike_signed_out()
  local s = short_screen({ SID })
  local function drawn() return icon_names(capture(function() s:draw() end)) end
  s:action("l2", "press")
  local n = drawn()
  check("L2 turns the dislike filled (thumb_down)", n.thumb_down == true and n.thumb_down_outline == nil)
  check("a disliked Short is not liked", not require("core.store").is_liked(SID))
  s:action("x", "press")
  n = drawn()
  check("X likes it and takes the dislike away", n.thumb_up == true and n.thumb_down_outline == true and n.thumb_down == nil)
  check("the like is stored", require("core.store").is_liked(SID))
  check("a like says so", App.toast_msg == I.t("library.liked"), App.toast_msg)
  s:action("l2", "press")
  n = drawn()
  check("L2 after a like dislikes and removes the like", n.thumb_down == true and n.thumb_up_outline == true and not require("core.store").is_liked(SID))
  s:action("l2", "press")
  n = drawn()
  check("a second L2 turns the dislike off", n.thumb_down_outline == true and n.thumb_down == nil)
end

function sc_shorts_like_and_dislike_signed_in()
  require("core.store").auth = auth_token()
  local s = short_screen({ SID })
  s:action("l2", "press")
  local r = last_req("acct/like")
  check("L2 sends a dislike to the account", r ~= nil and r.body.v == SID and r.body.status == "dislike", r and r.body.status)
  s:action("x", "press")
  r = last_req("acct/like")
  check("X after a dislike sends a like", r.body.status == "like", r.body.status)
  s:action("l2", "press")
  r = last_req("acct/like")
  check("L2 after a like sends a dislike (never both)", r.body.status == "dislike", r.body.status)
  s:action("l2", "press")
  r = last_req("acct/like")
  check("a second L2 sends none", r.body.status == "none", r.body.status)
  check("only the Short's own likes were sent", count_req("acct/like") == 4, count_req("acct/like"))
end

function sc_shorts_dislike_is_kept_for_the_session()
  local s = short_screen({ SID })
  s:action("l2", "press")
  local s2 = short_screen({ SID })             -- the same Short on another visit
  local n = icon_names(capture(function() s2:draw() end))
  check("the dislike is kept for the rest of the session", n.thumb_down == true and n.thumb_down_outline == nil)
end

function sc_shorts_comments_button()
  local s = short_screen({ SID })
  s:action("r2", "press")
  check("R2 asks the watch page of the Short for its comments", count_req("watch") == 1 and NET.open("watch").params.v == SID)
  check("nothing is pushed before the answer", #App.pushes == 0)
  s:action("r2", "press")
  check("a second press while the answer is on its way asks nothing more", count_req("watch") == 1)
  reply("watch", FX.watch)
  local top = App.top()
  check("the comments screen of the Short opens", top ~= nil and top.name == "comments" and top.token == FX.watch.commentsToken)
  local rc = NET.open("comments")
  check("the comments are asked with that token", rc ~= nil and rc.body.token == FX.watch.commentsToken)
  App.pop()
  check("back returns to the Short", App.top() == s)
  s:action("r2", "press")
  check("the token is kept: no second watch request", count_req("watch") == 1)
  check("and the comments open again", App.top() ~= nil and App.top().name == "comments")
  App.pop()
  local s2 = short_screen({ SID2 })
  s2:action("r2", "press")
  reply("watch", {})
  check("a Short without comments opens nothing", App.top() == s2)
  check("and says the comments could not be loaded", App.toast_msg == I.t("common.error"), App.toast_msg)
end

function sc_shorts_menu_subscribe_and_play()
  local s = short_screen({ SID })
  s.videos[1].title = "Chair prank"
  s.videos[1].channelId = FX.reel.video.channelId
  s.videos[1].channelName = "ZutiGang"
  s:action("y", "press")
  local sh = App.sheet
  local share = false
  for _, it in ipairs(sh and sh.items or {}) do if it.label == I.t("video.share") then share = true end end
  check("Y opens the menu of the Short", sh ~= nil and sh.title == "Chair prank")
  check("the menu has share", share)
  local cid = FX.reel.video.channelId
  s:action("start", "press")
  check("START subscribes to the channel", require("core.store").is_subscribed(cid))
  s:action("start", "press")
  check("START again unsubscribes", not require("core.store").is_subscribed(cid))
  local before = #P.log
  s:action("a", "press")
  check("A pauses or plays", #P.log == before + 1 and P.log[#P.log] == "toggle")
  check("a press shows the hints for a few seconds", s.hud_until > NOW and s.hud_until <= NOW + 3, s.hud_until)
end

function sc_shorts_up_down_a_b_and_right()
  local s = short_screen({ SID, SID2, SID3 }, 1)
  s:action("down", "press")
  check("down moves to the next Short", s.index == 2, s.index)
  check("the next Short plays", P.current and P.current.id == SID2)
  s:action("down", "press")
  s:action("down", "press")
  check("down stops at the last Short", s.index == 3, s.index)
  s:action("up", "press")
  check("up moves back", s.index == 2, s.index)
  s:action("up", "press"); s:action("up", "press")
  check("up stops at the first Short", s.index == 1, s.index)
  check("on the root screen B is not taken", s:action("b", "press") == false and App.pops == 0)
  check("LEFT goes to the rail", s:action("left", "press") == false)
  check("releases are not taken", s:action("a", "release") == false)
  s:action("right", "press")
  check("RIGHT opens the video page", App.top() ~= nil and App.top().name == "watch")
end

function sc_shorts_pushed_player_goes_back()
  local root = { name = "home" }
  App.stack = { root }
  local p = require("screens.shorts").new_player({ bare(SID), bare(SID2) }, 1)
  App.push(p)
  check("a pushed Short is on top", App.top() == p)
  local log = capture(function() p:draw() end)
  check("a pushed Short draws a back arrow", has(log.icon, "name", "arrow_back"))
  check("B goes back", p:action("b", "press") == true and App.top() == root and App.pops == 1)
end

function sc_shorts_draw_column_and_clip()
  E.picture = { w = 9, h = 16 }
  local s = short_screen({ SID })
  s:load_details(1)
  reply("reel/item", FX.reel)
  check("the details of the Short arrive", s.videos[1].channelName == "@zutigang", s.videos[1].channelName)
  local dx, dy, dw, dh = E.draw(38, 0, 442, 272)
  local log = capture(function() s:draw() end)
  check("four round buttons (like, dislike, comments, share)", discs(log) == 4, discs(log))
  local right_of_clip = true
  for _, d in ipairs(log.circle) do
    if d.r == 18 and d.cx - 18 < dx + dw then right_of_clip = false end
  end
  check("the column is right of the clip", right_of_clip)
  check("the column is on the screen", discs_in_screen(log))
  local track
  for _, r in ipairs(log.rect) do if r.h == 2 and r.alpha == 0.3 then track = r end end
  check("thin progress track: 2 px, 30% white, the clip's width, under it",
    track ~= nil and track.w == dw and track.x == dx and track.y == dy + dh - 2, track and (track.w .. "x" .. track.h) or "none")
  check("the search and menu hints are at the top right of the clip",
    has(log.icon, "name", "search") and has(log.icon, "name", "more_vert") and has(log.icon, "x", dx + dw - 26))
  check("no back arrow on the root screen", not has(log.icon, "name", "arrow_back"))
  check("the like count is drawn", has(log.line, "s", FX.reel.likes), FX.reel.likes)
  check("the comment count is drawn", has(log.line, "s", FX.reel.comments), FX.reel.comments)
  check("the subscribe pill is drawn", has(log.line, "s", I.t("video.subscribeShort")))
  check("the title is laid out", has(log.layout, "s", FX.reel.video.title))
  check("the channel's name is laid out", has(log.layout, "s", "@zutigang"))
end

function sc_shorts_draw_wide_clip_and_hints()
  E.picture = { w = 16, h = 9 }
  local s = short_screen({ SID })
  local log = capture(function() s:draw() end)
  check("a wide clip leaves no room at its right: no top hints", not has(log.icon, "name", "more_vert"))
  check("the buttons still stay on the screen", discs(log) == 4 and discs_in_screen(log), discs(log))
  s:action("x", "press")
  local hinted = capture(function() s:draw() end)
  check("a press shows the X hint", has(hinted.print, "s", "Ⓧ"))
  NOW = NOW + 4
  local later = capture(function() s:draw() end)
  check("the hint goes after 3 seconds", not has(later.print, "s", "Ⓧ"))
  NOW = NOW - 4
end

function sc_shorts_draw_states()
  E.picture = nil
  local s = short_screen({})
  s.state = "error"
  local log = capture(function() s:draw() end)
  check("error state: the error icon", has(log.icon, "name", "cloud_off"))
  check("error state: the error text", has(log.line, "s", I.t("common.error")))
  check("error state: the screen stays black", has(log.rect, "w", 480) and has(log.rect, "h", 272))
  s.state = "loading"
  local ok, err = pcall(function() s:draw() end)
  check("loading state draws", ok, err)
  local v = bare(SID)
  s.videos = { v }
  s.index = 1
  s.state = "ready"
  for _, st in ipairs { "loading", "buffering", "paused", "failed", "playing", "ended" } do
    P.state = st
    P.error_message = "a long message: " .. string.rep("エラー", 20)
    local ok2, err2 = pcall(function() capture(function() s:draw() end) end)
    check("state " .. st .. " draws", ok2, err2)
  end
  P.error_message = nil
  P.state = "playing"
  P.dur, P.pos = 100, 25
  local log = capture(function() s:draw() end)
  local played
  for _, r in ipairs(log.rect) do if r.h == 2 and r.alpha == 1 and r.w and r.w > 0 and r.w < 480 then played = r end end
  check("the played part is red, a quarter of the clip", played ~= nil and played.w > 0 and math.abs(played.w - 153 * 0.25) < 0.01, played and played.w)
  P.dur, P.pos = 0, 0
end

function sc_shorts_draw_long_and_missing_data()
  E.picture = { w = 9, h = 16 }
  local s = short_screen({ SID })
  local v = s.videos[1]
  v.title = string.rep("長い日本語のタイトルです。", 8)
  v.channelName = string.rep("チャンネル名", 6)
  v.channelAvatar = nil
  v.channelId = nil
  v.thumbnail = nil
  local ok, err = pcall(function() capture(function() s:draw() end) end)
  check("long title, long name, no picture, no channel id: draws", ok, err)
  local img = { getDimensions = function() return 1280, 720 end }
  IMG.pictures["https://i.ytimg.com/vi/" .. SID .. "/mqdefault.jpg"] = img
  v.channelAvatar = "https://yt3.ggpht.com/a.jpg"
  v.channelId = FX.reel.video.channelId
  s.entries = {}
  E.picture = nil
  ok, err = pcall(function() capture(function() s:draw() end) end)
  check("the thumbnail stands in while the picture loads", ok, err)
  s.videos[1] = bare("")
  ok, err = pcall(function() capture(function() s:draw() end) end)
  check("an empty id draws", ok, err)
end

-- Channel -----------------------------------------------------------------------------------------------------------
function sc_channel_live_tab_after_videos()
  local Channel = require("screens.channel")
  local ch = Channel.new(CH, "ANNnewsCH")
  reply("channel", FX.chan)
  check("no Live tab before its answer", tab_titles(ch) == "ホーム|動画|再生リスト|概要", tab_titles(ch))
  reply("channellive", live_answer())
  check("Live tab after Videos", tab_titles(ch) == "ホーム|動画|ライブ|再生リスト|概要", tab_titles(ch))
  check("Home stays selected", ch.tab == 1 and ch.tab_focus == 1)
  check("the Live tab carries its params", ch.info.tabs[3].params == LIVE_P)
  local ch2 = Channel.new(CH, "ANNnewsCH")
  reply("channellive", live_answer())
  reply("channel", FX.chan)
  check("the same when the Live answer comes first", tab_titles(ch2) == "ホーム|動画|ライブ|再生リスト|概要", tab_titles(ch2))
end

function sc_channel_without_live_tab()
  local Channel = require("screens.channel")
  local ch = Channel.new(CH, "ANNnewsCH")
  reply("channel", FX.chan)
  reply("channellive", absent_answer())
  check("no Live tab when the channel has none", tab_titles(ch) == "ホーム|動画|再生リスト|概要", tab_titles(ch))
end

function sc_channel_live_failure_is_asked_again()
  local Channel = require("screens.channel")
  local ch = Channel.new(CH, "ANNnewsCH")
  reply("channel", FX.chan)
  reply("channellive", nil, { code = "network", message = "network", status = 0 })
  check("no Live tab after a failed answer", tab_titles(ch) == "ホーム|動画|再生リスト|概要", tab_titles(ch))
  ch.feed:reload()
  check("the next load of the channel asks for the Live tab again", count_req("channellive") == 2, count_req("channellive"))
  reply("channel", FX.chan)
  reply("channellive", live_answer())
  check("and then it is there", tab_titles(ch) == "ホーム|動画|ライブ|再生リスト|概要", tab_titles(ch))
end

function sc_channel_live_answer_after_a_tab_change()
  local Channel = require("screens.channel")
  local ch = Channel.new(CH, "ANNnewsCH")
  reply("channel", FX.chan)
  ch:select_tab(3)
  ch.tab_focus = 3
  reply("channeltab", { items = {} })
  reply("channellive", live_answer())
  check("the Playlists tab is still the selected one", ch.tab == 4 and ch.info.tabs[ch.tab].title == "再生リスト", tostring(ch.tab))
  check("the focus moved with it", ch.tab_focus == 4, tostring(ch.tab_focus))
  check("the Live tab went in after Videos", tab_titles(ch) == "ホーム|動画|ライブ|再生リスト|概要", tab_titles(ch))
  local ch2 = Channel.new(CH, "ANNnewsCH")
  reply("channel", FX.chan)
  ch2:select_tab(4)
  reply("channeltab", { items = {} })
  reply("channellive", live_answer())
  check("About stays selected when it is the one chosen", ch2.tab == 5 and ch2.info.tabs[5].title == "概要", tostring(ch2.tab))
end

function sc_channel_existing_live_tab_not_repeated()
  local Channel = require("screens.channel")
  local info = JSON.decode(JSON.encode(FX.chan))
  table.insert(info.tabs, 2, { title = "ライブ", params = "EgdzdHJlYW1z8gYECgJ6AA%3D%3D" })
  local ch = Channel.new(CH, "ANNnewsCH")
  reply("channel", info)
  reply("channellive", live_answer())
  check("one Live tab, not two", live_tab_count(ch) == 1, live_tab_count(ch))
  check("no tab added", #ch.info.tabs == 5, #ch.info.tabs)
end

function sc_channel_live_tab_reuses_the_first_answer_then_asks_again()
  local Channel = require("screens.channel")
  local ch = Channel.new(CH, "ANNnewsCH")
  reply("channel", FX.chan)
  reply("channellive", live_answer())
  ch:select_tab(3)
  check("the first answer serves the Live tab: no request", count_req("channellive") == 1, count_req("channellive"))
  check("the Live rows are there", #ch.feed.items == 3, #ch.feed.items)
  local v = ch.feed.items[1].video
  check("byline: channel name filled", v.channelName == "ANNnewsCH", v.channelName)
  check("byline: channel id filled", v.channelId == CH, v.channelId)
  check("byline: channel picture filled", v.channelAvatar == FX.chan.avatar, v.channelAvatar)
  check("the Live tab pages with the WEB client", ch.feed.endpoint == "web", ch.feed.endpoint)
  ch.feed:more()
  local r = last_req("continuation")
  check("its continuation is asked with endpoint web", r ~= nil and r.body.endpoint == "web" and r.body.token == "CONT_LIVE_1",
    r and (tostring(r.body.endpoint) .. " " .. tostring(r.body.token)))
  reply("continuation", FX.live_page2)
  check("the continuation rows are appended", #ch.feed.items == 5, #ch.feed.items)
  check("and carry the byline", ch.feed.items[4].video.channelName == "ANNnewsCH", ch.feed.items[4].video.channelName)
  check("the endpoint stays web", ch.feed.endpoint == "web", ch.feed.endpoint)
  ch:select_tab(1)
  reply("channel", FX.chan)
  ch:select_tab(3)
  check("a later visit asks the Live tab again", count_req("channellive") == 2, count_req("channellive"))
end

function sc_channel_ordinary_tab_continuation_gets_the_byline()
  local Channel = require("screens.channel")
  local ch = Channel.new(CH, "ANNnewsCH")
  reply("channel", FX.chan)
  reply("channellive", absent_answer())
  ch:select_tab(2)
  reply("channeltab", { items = FX.live_page.items, continuation = "CONT_VIDEOS_1" })
  ch.feed:more()
  reply("continuation", { items = FX.live_page2.items })
  check("the Videos tab's next page carries the byline", ch.feed.items[#ch.feed.items].video.channelName == "ANNnewsCH")
end

function sc_channel_live_rows_show_their_badges()
  local Channel = require("screens.channel")
  local ch = Channel.new(CH, "ANNnewsCH")
  reply("channel", FX.chan)
  reply("channellive", live_answer())
  ch:select_tab(3)
  ch.feed.items[2].video.isLive = true
  ch.feed.items[2].video.isUpcoming = false
  local log = capture(function() ch:draw() end)
  check("upcoming rows show their badge", has(log.print, "s", I.t("video.upcoming")))
  check("a live row shows LIVE", has(log.print, "s", I.t("video.live")))
end

function sc_channel_draw_states()
  local Channel = require("screens.channel")
  local ch = Channel.new(CH, "")
  local ok, err = pcall(function() capture(function() ch:draw() end) end)
  check("draws while the channel loads", ok, err)
  local info = JSON.decode(JSON.encode(FX.chan))
  info.avatar = nil
  info.name = string.rep("とても長いチャンネル名", 5)
  reply("channel", info)
  reply("channellive", live_answer())
  ok, err = pcall(function() capture(function() ch:draw() end) end)
  check("draws with no picture and a long name", ok, err)
  local log = capture(function() ch:draw() end)
  check("the Live tab title is drawn", has(log.line, "s", I.t("channel.live")))
  ch:select_tab(3)
  ok, err = pcall(function() capture(function() ch:draw() end) end)
  check("draws the Live tab", ok, err)
end

-- Library: the account's history ----------------------------------------------------------------------------------
local lib = nil
local function library() lib = lib or require("screens.library"); return lib end

function sc_history_is_the_accounts_only()
  local store = require("core.store")
  store.add_history(bare(SID), 5, 60)           -- a play of this device, newer than the account's list
  store.auth = auth_token()
  local h = library().account("history")
  reply("acct/browse", { items = FX.live_page.items })
  local ids = {}
  for i, it in ipairs(h.feed.items) do ids[i] = it.video.id end
  check("the account's list only", table.concat(ids, ",") == "7vwB1RtoRkA,UBmR9Qe70jA,4mi_O16qlAA", table.concat(ids, ","))
  check("no play of this device is mixed in", not table.concat(ids, ","):find(SID, 1, true))
end

function sc_history_account_error_is_an_error()
  local store = require("core.store")
  store.add_history(bare(SID), 5, 60)
  store.auth = auth_token()
  local h = library().account("history")
  reply("acct/browse", nil, { code = "network", message = "network", status = 0 })
  check("an error is shown as an error", h.feed.state == "error" and #h.feed.items == 0, h.feed.state)
end

function sc_history_resume_asks_again()
  require("core.store").auth = auth_token()
  local h = library().account("history")
  App.stack = { { name = "you" } }
  App.push(h)
  reply("acct/browse", { items = FX.live_page.items })
  App.push({ name = "watch" })
  App.pop()
  check("back on top, the history is asked again", count_req("acct/browse") == 2, count_req("acct/browse"))
  reply("acct/browse", { items = FX.live_page2.items })
  check("the new answer is the list", #h.feed.items == 2 and h.feed.items[1].video.id == "IZqtVorrqdQ", #h.feed.items)
end

function sc_history_resume_skips_busy_and_scrolled()
  require("core.store").auth = auth_token()
  local h = library().account("history")
  App.stack = { { name = "you" } }
  App.push(h)
  reply("acct/browse", { items = FX.live_page.items })
  App.push({ name = "watch" }); App.pop()
  check("the first return asks", count_req("acct/browse") == 2)
  App.push({ name = "watch" }); App.pop()
  check("a return while a request is on its way asks nothing more", count_req("acct/browse") == 2, count_req("acct/browse"))
  reply("acct/browse", { items = FX.live_page.items })
  h.list.target = 120
  App.push({ name = "watch" }); App.pop()
  check("a list scrolled down keeps its place: no request", count_req("acct/browse") == 2, count_req("acct/browse"))
end

function sc_history_asks_again_15_seconds_later_only_when_on_top()
  NOW = 1000
  require("core.store").auth = auth_token()
  local h = library().account("history")
  App.stack = { { name = "you" } }
  App.push(h)
  reply("acct/browse", { items = FX.live_page.items })
  App.push({ name = "watch" }); App.pop()
  reply("acct/browse", { items = FX.live_page.items })
  NOW = 1014.9
  App.update(1 / 60)
  check("not before 15 s", count_req("acct/browse") == 2, count_req("acct/browse"))
  NOW = 1015
  App.update(1 / 60)
  check("15 s later, on top: asked again", count_req("acct/browse") == 3, count_req("acct/browse"))
  reply("acct/browse", { items = FX.live_page.items })
  App.update(1 / 60)
  check("once only", count_req("acct/browse") == 3, count_req("acct/browse"))

  -- covered by the watch page when the 15 s are up: not asked
  App.push({ name = "watch" }); App.pop()
  reply("acct/browse", { items = FX.live_page.items })
  App.push({ name = "watch" })
  NOW = 1100
  App.update(1 / 60)
  check("covered by another screen: not asked", count_req("acct/browse") == 4, count_req("acct/browse"))
  App.pop()
end

function sc_history_15_seconds_not_while_busy_or_scrolled()
  NOW = 1000
  require("core.store").auth = auth_token()
  local h = library().account("history")
  App.stack = { h }
  reply("acct/browse", { items = FX.live_page.items })
  App.push({ name = "watch" }); App.pop()
  NOW = 1015
  App.update(1 / 60)
  check("busy: no request at 15 s (the one from the return is waiting)", count_req("acct/browse") == 2, count_req("acct/browse"))
  reply("acct/browse", { items = FX.live_page.items })
  h.list.target = 60                           -- scrolled down
  NOW = 1030
  App.push({ name = "watch" }); App.pop()      -- back on top: the 15 s are set again, the list keeps its place
  NOW = 1045
  App.update(1 / 60)
  check("scrolled down: no request 15 s later", count_req("acct/browse") == 2, count_req("acct/browse"))
end

function sc_history_answer_for_another_account_is_dropped()
  local store = require("core.store")
  store.auth = auth_token()
  local h = library().account("history")
  App.stack = { h }
  store.auth = auth_token()                    -- signed in as another account meanwhile
  reply("acct/browse", { items = FX.live_page.items })
  check("the first account's list is not shown", #h.feed.items == 0, #h.feed.items)
  check("the list is asked for the account that is signed in now", count_req("acct/browse") == 2, count_req("acct/browse"))
  reply("acct/browse", { items = FX.live_page2.items })
  check("and it is shown", #h.feed.items == 2 and h.feed.items[1].video.id == "IZqtVorrqdQ", #h.feed.items)
end

function sc_history_answer_after_sign_out_is_dropped()
  local store = require("core.store")
  store.auth = auth_token()
  local h = library().account("history")
  App.stack = { h }
  store.auth = nil
  reply("acct/browse", { items = FX.live_page.items })
  check("nothing of the account is shown", #h.feed.items == 0, #h.feed.items)
  check("signed out: the list asks for the sign-in", h.feed.state == "error" and h.feed.error ~= nil and h.feed.error.code == "auth", h.feed.state)
  check("no request while signed out", count_req("acct/browse") == 1, count_req("acct/browse"))
end

function sc_history_sign_out_on_screen_clears_the_list()
  local store = require("core.store")
  store.auth = auth_token()
  local h = library().account("history")
  App.stack = { h }
  reply("acct/browse", { items = FX.live_page.items })
  check("the list is shown", #h.feed.items == 3, #h.feed.items)
  store.auth = nil
  App.update(1 / 60)
  check("after a sign-out on the spot the list is cleared", #h.feed.items == 0 and h.feed.state == "error", h.feed.state)
end

function sc_history_continuation_of_another_account_is_dropped()
  local store = require("core.store")
  store.auth = auth_token()
  local h = library().account("history")
  App.stack = { h }
  reply("acct/browse", { items = FX.live_page.items, continuation = "CONT_ACC_1" })
  h.feed:more()
  local r = last_req("continuation")
  check("the next page is asked (tv endpoint)", r ~= nil and r.body.token == "CONT_ACC_1" and r.body.endpoint == "tv")
  store.auth = auth_token()
  reply("continuation", { items = FX.live_page2.items })
  check("the other account's rows are not appended", #h.feed.items == 0, #h.feed.items)
  check("the list is loaded again for the account signed in now", count_req("acct/browse") == 2, count_req("acct/browse"))
end

function sc_history_signed_out_is_the_device_history()
  local store = require("core.store")
  store.add_history(bare(SID), 1, 100)
  store.add_history(bare(SID2), 1, 100)
  local s = library().stored("history")
  check("signed out: the device history", #s.feed.items == 2, #s.feed.items)
  check("and no request", count_req("acct/browse") == 0)
end

function sc_history_draws()
  require("core.store").auth = auth_token()
  local h = library().account("history")
  App.stack = { h }
  local ok, err = pcall(function() capture(function() h:draw() end) end)
  check("loading state draws", ok, err)
  reply("acct/browse", { items = FX.live_page.items })
  h.feed.items[1].video.title = string.rep("とても長い日本語のタイトル", 6)
  h.feed.items[1].video.thumbnail = ""
  h.feed.items[1].video.channelAvatar = nil
  ok, err = pcall(function() capture(function() h:draw() end) end)
  check("items with a long title and no picture draw", ok, err)
  h.feed:clear()
  h.feed:set_page({ items = {} })
  ok, err = pcall(function() capture(function() h:draw() end) end)
  check("empty history draws", ok, err)
  local e = library().account("history")
  App.stack = { e }
  reply("acct/browse", nil, { code = "network", message = "network", status = 0 })
  ok, err = pcall(function() capture(function() e:draw() end) end)
  check("error state draws", ok, err)
end

function sc_historymerge_is_gone()
  local ok = pcall(require, "core.historymerge")
  check("core.historymerge does not load", not ok)
end

function sc_channel_live_tab_without_videos_tab()
  local Channel = require("screens.channel")
  local info = JSON.decode(JSON.encode(FX.chan))
  table.remove(info.tabs, 2)                   -- no Videos tab: the Live tab goes in after the first tab
  local ch = Channel.new(CH, "ANNnewsCH")
  reply("channel", info)
  reply("channellive", live_answer())
  check("without a Videos tab the Live tab follows the first one", tab_titles(ch) == "ホーム|ライブ|再生リスト|概要", tab_titles(ch))
  local info2 = JSON.decode(JSON.encode(FX.chan))
  table.remove(info2.tabs, 2)
  local ch2 = Channel.new(CH, "ANNnewsCH")
  reply("channel", info2)
  ch2:select_tab(2)                            -- Playlists is selected when the Live tab goes in before it
  ch2.tab_focus = 2
  reply("channeltab", { items = {} })
  reply("channellive", live_answer())
  check("the selection moves with its tab", ch2.tab == 3 and ch2.info.tabs[ch2.tab].title == "再生リスト", tostring(ch2.tab))
  check("and so does the focus", ch2.tab_focus == 3, tostring(ch2.tab_focus))
end

function sc_icons_and_strings_exist()
  local D = require("ui.draw")
  for _, n in ipairs { "thumb_up", "thumb_up_outline", "thumb_down", "thumb_down_outline", "comment_outline", "share_outline",
    "arrow_back", "search", "more_vert", "play_arrow", "cloud_off", "swap_vert" } do
    check("icon " .. n .. " is in the icon set", D.has_icon(n), n)
  end
  for _, k in ipairs { "video.dislike", "video.share", "video.subscribeShort", "video.subscribed", "video.subscribe",
    "video.live", "video.upcoming", "channel.live", "common.loading", "common.error", "common.retry", "library.liked",
    "library.history", "library.watchLater", "library.playlists", "library.emptyHistory", "common.empty",
    "account.signInRequired", "comments.title", "comments.empty" } do
    check("string " .. k .. " exists", I.has(k), k)
  end
end

--- runs one scenario; an error inside it is a failed check
function run(name)
  local ok, err = pcall(_G[name])
  if not ok then check(name .. " raised an error", false, err) end
end
function results_of_run() return results_json() end
'''

SCENARIOS = [
    "sc_shorts_like_and_dislike_signed_out",
    "sc_shorts_like_and_dislike_signed_in",
    "sc_shorts_dislike_is_kept_for_the_session",
    "sc_shorts_comments_button",
    "sc_shorts_menu_subscribe_and_play",
    "sc_shorts_up_down_a_b_and_right",
    "sc_shorts_pushed_player_goes_back",
    "sc_shorts_draw_column_and_clip",
    "sc_shorts_draw_wide_clip_and_hints",
    "sc_shorts_draw_states",
    "sc_shorts_draw_long_and_missing_data",
    "sc_channel_live_tab_after_videos",
    "sc_channel_without_live_tab",
    "sc_channel_live_failure_is_asked_again",
    "sc_channel_live_answer_after_a_tab_change",
    "sc_channel_existing_live_tab_not_repeated",
    "sc_channel_live_tab_reuses_the_first_answer_then_asks_again",
    "sc_channel_ordinary_tab_continuation_gets_the_byline",
    "sc_channel_live_rows_show_their_badges",
    "sc_channel_draw_states",
    "sc_channel_live_tab_without_videos_tab",
    "sc_icons_and_strings_exist",
    "sc_history_is_the_accounts_only",
    "sc_history_account_error_is_an_error",
    "sc_history_resume_asks_again",
    "sc_history_resume_skips_busy_and_scrolled",
    "sc_history_asks_again_15_seconds_later_only_when_on_top",
    "sc_history_15_seconds_not_while_busy_or_scrolled",
    "sc_history_answer_for_another_account_is_dropped",
    "sc_history_answer_after_sign_out_is_dropped",
    "sc_history_sign_out_on_screen_clears_the_list",
    "sc_history_continuation_of_another_account_is_dropped",
    "sc_history_signed_out_is_the_device_history",
    "sc_history_draws",
    "sc_historymerge_is_gone",
]


def run_scenario(name, save_dir):
    lua = LuaRuntime(unpack_returned_tuples=True)
    g = lua.globals()
    g.APP_DIR = APP
    g.SAVEDIR = save_dir
    g.FIXTURES_JSON = FIXTURES
    lua.execute(SETUP)
    g.run(name)
    return json.loads(g.results_of_run())


def main():
    import shutil
    import tempfile
    fails = total = 0
    for name in SCENARIOS:
        tmp = tempfile.mkdtemp(prefix="pt_m17_screens_")
        try:
            for r in run_scenario(name, tmp):
                total += 1
                print("%-72s %s %s" % (r["name"], "ok" if r["ok"] else "FAIL", "" if r["ok"] else r["detail"]))
                if not r["ok"]:
                    fails += 1
        finally:
            shutil.rmtree(tmp, ignore_errors=True)
    print()
    print("%d checks, %d failed" % (total, fails))
    if fails:
        print("FAILED")
        return 1
    print("ALL OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
