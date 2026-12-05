-- Shorts: a pager of vertical clips that loop (ShortsViewController in the original, 10-shorts.js in the PWA).
-- The clip stays centred (Engine.draw); beside it the layout of the official app: a column of round buttons on the right
-- (like, dislike, comments, share, and the channel's picture at the foot), the channel row and the title on the left, a thin
-- progress line under the clip.  It is always dark.  A Short opened from another screen is pushed, with a back arrow.
local theme = require("ui.theme")
local D = require("ui.draw")
local T = require("ui.text")
local Player = require("player.player")
local Engine = require("player.engine")
local Net = require("core.net")
local Img = require("core.img")
local store = require("core.store")
local account = require("core.account")
local nav = require("core.nav")
local I = require("core.i18n")
local U = require("lib.util")
local Comments = require("screens.comments")

local c = theme.c
local W, H = theme.W, theme.H
local WHITE, SHADOW = { 1, 1, 1, 1 }, { 0, 0, 0, 0.6 }
local PALE = theme.rgb("#a6d9ff")          -- a button that is on (a liked or disliked Short)

-- the column and the text (480 x 272)
local DISC = 36                            -- a round button
local CAP_H = 12                           -- its caption, under it
local ACT_PITCH = DISC + CAP_H + 4         -- from one button to the next
local COL_W = 64                           -- the column; captions are centred in it
local CHAN = 36                            -- the channel's picture: a rounded square with a white border
local ROW = 28                             -- the channel row: picture, name, subscribe pill
local GAP = 14                             -- from the clip to the column
local BOTTOM = 12                          -- the column and the text end this far above the foot
local HINT_SECS = 3                        -- the button hints show this long after a press

--- session state shared by all the players: the Shorts the viewer marked 低評価
local disliked = {}

local Shorts = {}
Shorts.__index = Shorts

local function bare(id)
  return { id = id, title = "", channelName = "", channelId = "", channelAvatar = "", thumbnail = "", duration = "", views = "", published = "",
    isLive = false, isUpcoming = false, isShort = true }
end

local function new(rooted)
  local self = setmetatable({ name = "shorts", videos = {}, index = 0, entries = {}, requested = {}, loading_seq = false, seeded = false,
    active = false, rooted = rooted, hide_mini = true, hud_until = 0, captures_shoulders = false, comment_tokens = {} }, Shorts)
  return self
end

function Shorts.new() return new(true) end

--- opened from a shelf of Shorts: `list` of videos, start at `index`
function Shorts.new_player(list, index)
  local s = new(false)
  s.videos = {}
  for _, v in ipairs(list) do s.videos[#s.videos + 1] = v end
  s.seeded = true
  s.start_index = index or 1
  return s
end

function Shorts:enter()
  self.active = true
  if self.start_index then
    local i = self.start_index
    self.start_index = nil
    self:activate(i)
    local last = self.videos[#self.videos]
    if last then self:fetch_sequence(last.id) end
  end
end

function Shorts:resume()
  self.active = true
  if not self.seeded then self:seed() end
  if self.index > 0 and not (Player.current and self.videos[self.index] and Player.current.id == self.videos[self.index].id) then
    self:activate(self.index)
  end
  App.dirty = true
end

function Shorts:suspend() self.active = false end
function Shorts:leave() self.active = false; self:stop() end
function Shorts:leave_view() self.active = false; self:stop() end

function Shorts:stop()
  if self.playing then
    self.playing = false
    Player.loops, Player.no_history = self.prev_loops or false, false
    Player.stop()
  end
end

---------------------------------------------------------------------------------------------------------------------
-- data
---------------------------------------------------------------------------------------------------------------------
function Shorts:seed()
  if self.seeding then return end
  self.seeding = true
  self.state = "loading"
  Net.post("home", { seen = {}, fresh = false }, function(err, page)
    self.seeding = false
    if err then self.state = "error"; self.err = err; return end
    local all = {}
    for _, it in ipairs(page.items or {}) do
      if it.type == "video" then all[#all + 1] = it.video
      elseif it.type == "shorts" then for _, v in ipairs(it.videos) do all[#all + 1] = v end end
    end
    local shorts = {}
    for _, v in ipairs(all) do if v.isShort then shorts[#shorts + 1] = v end end
    self.seeded = true
    if #shorts > 0 then
      self.videos = shorts
      self:activate(1)
    end
    local seed = #shorts > 0 and shorts[#shorts].id or (all[1] and all[1].id)
    if seed then self:fetch_sequence(seed) elseif #shorts == 0 then self.state = "error" end
  end)
end

function Shorts:fetch_sequence(seed)
  if self.loading_seq then return end
  self.loading_seq = true
  Net.get("reel/seq", { seed = seed }, function(err, r)
    self.loading_seq = false
    if err then if #self.videos == 0 then self.state = "error"; self.err = err end; return end
    local known = {}
    for _, v in ipairs(self.videos) do known[v.id] = true end
    local fresh = {}
    for _, id in ipairs(r.ids or {}) do if not known[id] then fresh[#fresh + 1] = bare(id) end end
    local was_empty = #self.videos == 0
    for _, v in ipairs(fresh) do self.videos[#self.videos + 1] = v end
    if was_empty and #self.videos > 0 then self:activate(1) end
    if #self.videos == 0 then self.state = "error" end
    App.dirty = true
  end)
end

function Shorts:load_details(i)
  local v = self.videos[i]
  if not v or self.entries[v.id] or self.requested[v.id] then return end
  self.requested[v.id] = true
  Net.get("reel/item", { v = v.id }, function(err, entry)
    if err or not entry then return end
    self.entries[v.id] = entry
    local m = U.copy(v)
    for _, k in ipairs { "title", "channelName", "channelId", "channelAvatar" } do
      if entry.video and entry.video[k] and entry.video[k] ~= "" then m[k] = entry.video[k] end
    end
    local j
    for n, x in ipairs(self.videos) do if x.id == v.id then j = n; break end end
    if j then self.videos[j] = m end
    if Player.current and Player.current.id == m.id then Player.update_metadata(m) end
    App.dirty = true
  end)
end

function Shorts:activate(i)
  if i < 1 or i > #self.videos then return end
  self.index = i
  local v = self.videos[i]
  if not self.playing then self.prev_loops = Player.loops end
  self.playing = true
  Player.loops = true
  Player.no_history = true
  Player.play(v, nil, nil)
  self:load_details(i)
  self:load_details(i + 1)
  self.state = "ready"
  self.hud_until = love.timer.getTime() + 5
  if i >= #self.videos - 2 and #self.videos > 0 then self:fetch_sequence(self.videos[#self.videos].id) end
  App.dirty = true
end

---------------------------------------------------------------------------------------------------------------------
-- buttons
---------------------------------------------------------------------------------------------------------------------
--- the hints of the buttons show for a few seconds after a press
function Shorts:flash()
  self.hud_until = love.timer.getTime() + HINT_SECS
  App.dirty = true
end

--- 低評価: the Short is disliked or not.  A dislike takes the like away, and the account is told the same.
function Shorts:toggle_dislike(v)
  local on = not disliked[v.id]
  disliked[v.id] = on or nil
  account.set_like(v, on and "dislike" or "none")
end

--- the comments of a Short: its watch page gives the token (asked once per Short)
function Shorts:open_comments(v)
  local known = self.comment_tokens[v.id]
  if known then self:show_comments(v, known); return end
  if self.comments_asked == v.id then return end
  self.comments_asked = v.id
  App.toast(I.t("common.loading"), 1.5)
  Net.get("watch", { v = v.id }, function(err, w)
    if self.comments_asked == v.id then self.comments_asked = nil end
    if err or type(w) ~= "table" or not w.commentsToken then App.toast(I.t("common.error")); return end
    local t = { token = w.commentsToken, sort = w.commentSortTokens or {}, count = w.commentCount or "" }
    self.comment_tokens[v.id] = t
    self:show_comments(v, t)
  end)
end

function Shorts:show_comments(v, t)
  if App.top() ~= self then return end          -- the screen was left meanwhile
  App.push(Comments.new(t.token, t.sort, t.count, nil, v))
end

---------------------------------------------------------------------------------------------------------------------
-- input
---------------------------------------------------------------------------------------------------------------------
function Shorts:action(act, kind)
  if kind == "release" then return false end
  local v = self.videos[self.index]
  if act == "down" then
    if self.index < #self.videos then self:activate(self.index + 1) end
    return true
  elseif act == "up" then
    if self.index > 1 then self:activate(self.index - 1) end
    return true
  elseif act == "a" then
    if self.state == "error" then self.seeded = false; self:seed(); return true end
    if Player.state == "failed" then Player.retry() else Player.toggle() end
    self:flash()
    return true
  elseif act == "x" and v then                  -- like
    disliked[v.id] = nil                        -- liking takes a dislike away
    account.toggle_like(v)
    if store.is_liked(v.id) then App.toast(I.t("library.liked")) end
    self:flash()
    return true
  elseif act == "l2" and v then                 -- dislike (L2: the shoulder next to the column's second button)
    self:toggle_dislike(v)
    self:flash()
    return true
  elseif act == "r2" and v then                 -- comments (R2)
    self:open_comments(v)
    self:flash()
    return true
  elseif act == "y" and v then                  -- the menu: watch later, playlist, channel, download, share
    nav.video_menu(v)
    return true
  elseif act == "right" and v then              -- the video's own page
    Player.loops = self.prev_loops or false
    Player.no_history = false
    nav.play(v)
    return true
  elseif act == "start" and v and v.channelId and v.channelId ~= "" then
    account.toggle_subscribe({ id = v.channelId, name = v.channelName, avatar = v.channelAvatar })
    App.toast(store.is_subscribed(v.channelId) and I.t("video.subscribed") or I.t("video.subscribe"))
    self:flash()
    return true
  elseif act == "b" and not self.rooted then
    App.pop()
    return true
  end
  return false
end

---------------------------------------------------------------------------------------------------------------------
-- draw
---------------------------------------------------------------------------------------------------------------------
function Shorts:update(dt)
  if self.playing then App.dirty = true end
end

--- one round button of the column, its caption under it, and the hint of its button while it shows
local function button(cx, top, icon, on, caption, hint)
  D.circle(cx, top + DISC / 2, DISC / 2, c.black, 0.4)
  D.icon(icon, cx - 11, top + DISC / 2 - 11, 22, on and PALE or WHITE)
  if caption and caption ~= "" then
    T.line(caption, cx - COL_W / 2 + 1, top + DISC + 1, COL_W, 10, "medium", SHADOW, "center")
    T.line(caption, cx - COL_W / 2, top + DISC, COL_W, 10, "medium", WHITE, "center")
  end
  if hint then T.print(hint, cx - DISC / 2 - 6 - T.width(hint, 10, "bold"), top + DISC / 2 - 6, 10, "bold", WHITE) end
end

--- the channel's picture: a rounded square with a white border (a placeholder until it has loaded)
local function channel_picture(cx, top, url)
  local x = cx - CHAN / 2
  local img = Img.get(url)
  if img then D.image(img, x, top, CHAN, CHAN, 6) else D.rect(x, top, CHAN, CHAN, c.surface_high, 6) end
  D.outline(x, top, CHAN, CHAN, WHITE, 6, 2)
end

--- darkens a band of the picture where text lies over it
local function shade(x, w, y0, y1)
  local n = 8
  local band = (y1 - y0) / n
  for i = 0, n - 1 do D.rect(x, y0 + i * band, w, band + 1, c.black, 0, 0.7 * (i + 1) / n) end
end

function Shorts:draw_error_or_loading(x0, w)
  if self.state == "error" then
    D.icon("cloud_off", x0 + w / 2 - 16, H / 2 - 36, 32, WHITE)
    T.line(I.t("common.error"), x0, H / 2 + 4, w, 13, "medium", WHITE, "center")
    T.line("Ⓐ " .. I.t("common.retry"), x0, H / 2 + 24, w, 12, "medium", c.link, "center")
  else
    D.spinner(x0 + w / 2, H / 2, 14, WHITE)
  end
end

function Shorts:draw()
  D.rect(0, 0, W, H, c.black)
  local x0, w = App.content_rect()
  local v = self.videos[self.index]
  if not v then self:draw_error_or_loading(x0, w) else self:draw_playing(v, x0, w) end
  -- opened from another screen: a back arrow (B goes back)
  if not self.rooted then D.icon("arrow_back", 4, 4, 22, WHITE) end
end

function Shorts:draw_playing(v, x0, w)
  -- the clip, centred; without a picture yet the thumbnail stands in, or a 9:16 box while it loads
  local dx, dy, dw, dh = Engine.draw(x0, 0, w, H)
  if not dx then
    dx, dy, dw, dh = x0 + (w - H * 9 / 16) / 2, 0, H * 9 / 16, H
    local thumb = (v.thumbnail and v.thumbnail ~= "") and v.thumbnail or Img.thumb_url(v)
    local img = Img.get(thumb)
    if img then
      local iw, ih = img:getDimensions()
      local s = math.min(w / iw, H / ih)
      dx, dy, dw, dh = x0 + (w - iw * s) / 2, (H - ih * s) / 2, iw * s, ih * s
      love.graphics.setColor(1, 1, 1, 0.6)
      love.graphics.draw(img, dx, dy, 0, s, s)
    end
  end
  local hud = love.timer.getTime() < self.hud_until
  -- no room beside the clip (a wide picture): the controls lie over its edges, and the text over a shade
  local overlay = (x0 + w) - (dx + dw) < COL_W + GAP
  local col_x = overlay and (x0 + w - COL_W - 8) or (dx + dw + GAP)
  local lx0, lx1
  if dx - x0 >= 120 then lx0, lx1 = x0 + 10, dx - 12 else lx0, lx1 = dx + 10, col_x - 10 end
  local lw = lx1 - lx0
  local over = overlay or dx - x0 < 120

  if over then shade(dx, dw, H * 0.55, H) end

  -- the playing state, over the middle of the clip
  local cx, cy = dx + dw / 2, dy + dh / 2
  local st = Player.state
  if st == "loading" or st == "buffering" then D.spinner(cx, cy, 14, WHITE)
  elseif st == "paused" then D.icon("play_arrow", cx - 28, cy - 28, 56, WHITE, 0.9)
  elseif st == "failed" then
    local b = T.layout(Player.error_message or "", math.max(60, math.min(150, dw - 8)), { size = 11, weight = "medium", lines = 5, pitch = 15 })
    T.draw_block(b, cx - b.w / 2, cy - b.h / 2, WHITE)
  end

  -- thin progress line under the clip: a track of 30% white, the played part in red
  local by = dy + dh - 2
  D.rect(dx, by, dw, 2, WHITE, 0, 0.3)
  local dur = Player.duration()
  if dur > 0 then D.rect(dx, by, dw * U.clamp(Player.position() / dur, 0, 1), 2, c.red) end

  -- top: the counter, and the search / menu hints at the top right of the clip (not when they would lie on the picture)
  T.print(string.format("%d/%d", self.index, #self.videos), math.max(dx + 8, self.rooted and 0 or 34), dy + 8, 10, "regular", c.secondary)
  if not overlay then
    D.icon("search", dx + dw - 50, dy + 6, 20, WHITE)
    D.icon("more_vert", dx + dw - 26, dy + 6, 20, WHITE)
    if hud then T.print("Ⓨ", dx + dw - 26, dy + 28, 10, "bold", WHITE) end
  end

  -- the column on the right: like, dislike, comments, share, and the channel's picture at the foot
  local chan_top = H - BOTTOM - CHAN
  local share_top = chan_top - 10 - (DISC + CAP_H)
  local cm_top = share_top - ACT_PITCH
  local dis_top = cm_top - ACT_PITCH
  local like_top = dis_top - ACT_PITCH
  local ccx = col_x + COL_W / 2
  local entry = self.entries[v.id]
  local liked = store.is_liked(v.id)
  local disl = disliked[v.id] == true
  button(ccx, like_top, liked and "thumb_up" or "thumb_up_outline", liked, entry and entry.likes or "", hud and "Ⓧ" or nil)
  button(ccx, dis_top, disl and "thumb_down" or "thumb_down_outline", disl, I.t("video.dislike"), hud and "L2" or nil)
  button(ccx, cm_top, "comment_outline", false, entry and entry.comments or "", hud and "R2" or nil)
  button(ccx, share_top, "share_outline", false, I.t("video.share"), nil)
  channel_picture(ccx, chan_top, Img.avatar_url(v.channelAvatar, 64))

  -- the text on the left: the channel row (picture, name, subscribe pill), then the title, three lines at most
  if lw >= 60 then
    local tb = T.layout(v.title or "", lw, { size = 12, lines = 3, pitch = 15 })
    local ty = H - 14 - tb.h
    T.draw_block(tb, lx0, ty, WHITE)
    local row = ty - 8 - ROW
    local has_pill = v.channelId ~= nil and v.channelId ~= ""
    local subbed = has_pill and store.is_subscribed(v.channelId)
    local label = subbed and I.t("video.subscribed") or I.t("video.subscribeShort")
    local pill_w = has_pill and (T.width(label, 11, "medium") + 16) or 0
    D.avatar(Img.get(Img.avatar_url(v.channelAvatar, 64)), lx0 + ROW / 2, row + ROW / 2, ROW)
    local nw = lw - 34 - pill_w - (has_pill and 6 or 0)
    if nw >= 30 and v.channelName and v.channelName ~= "" then
      local nb = T.layout(v.channelName, nw, { size = 13, weight = "bold", lines = 1 })
      T.draw_block(nb, lx0 + 34, row + (ROW - nb.h) / 2, WHITE)
    end
    if has_pill then
      local px = lx0 + lw - pill_w
      D.rect(px, row + 4, pill_w, 20, subbed and { 0, 0, 0, 0.4 } or WHITE, 10)
      T.line(label, px + 8, row + 7, pill_w - 16, 11, "medium", subbed and WHITE or c.black, "center")
      if hud then T.print("START", px + pill_w + 4, row + 7, 10, "bold", WHITE) end
    end
  end
end

return Shorts
