-- Live chat (LiveChatPanel.swift; the PWA's ChatPanel): the messages of the stream on screen, the newest at the bottom.  The session
-- belongs to the watch screen (core/livechat.lua): this screen shows it and tells it whether it is shown (polls sooner then).
-- Buttons: X = Top chat / Live chat, A = ask again after a failure, START = back to the newest message, B = back.  Up / down
-- and L2 / R2 scroll; scrolling up stops following the newest message, scrolling to the bottom starts it again.
local theme = require("ui.theme")
local D = require("ui.draw")
local T = require("ui.text")
local NavBar = require("ui.navbar")
local I = require("core.i18n")
local U = require("lib.util")
local LiveChat = require("core.livechat")

local c = theme.c
local W, H = theme.W, theme.H
local FOOT = 18            -- the hint line at the bottom
local STATUS = 20          -- the line that says the chat ended or failed (under the messages)
local RW = W - 6           -- a row is this wide (the scroll bar takes the rest)
local STEP = 40            -- px of one scroll step (up / down)
local MAX_LINES = 6        -- a message is shown in at most this many lines

local BADGE = {
  owner = { key = "livechat.badge.owner", bg = "#ffd600", fg = "#0f0f0f" },
  moderator = { key = "livechat.badge.moderator", bg = "#5e85f2", fg = "#ffffff" },
  member = { key = "livechat.badge.member", bg = "#2ca640", fg = "#ffffff" },
}

local function hex(v)
  if type(v) == "string" and v:match("^#%x%x%x%x%x%x$") then return theme.rgb(v) end
  return nil
end

--- black or white, whichever reads better on the colour: 0.299r + 0.587g + 0.114b above 0.6 is light (as the PWA's textOn)
local function text_on(col)
  local lum = 0.299 * col[1] + 0.587 * col[2] + 0.114 * col[3]
  if lum > 0.6 then return { 0.06, 0.06, 0.06, 1 } end
  return { 1, 1, 1, 1 }
end

--- the layout of one message for the width w (kept on the message: it is the same until the width changes)
local function build(m, w)
  local paid = m.kind == "superChat" or m.kind == "superSticker"
  local inner = paid and (w - 32) or (w - 24)
  local lay = { paid = paid, w = w }
  local key = (m.isOwner and "owner") or (m.isModerator and "moderator") or (m.isMember and "member") or nil
  local bd = key and BADGE[key] or nil
  local bw = 0
  if bd then
    lay.badge_text = I.t(bd.key)
    bw = T.width(lay.badge_text, 9, "bold") + 10
    lay.badge_bg, lay.badge_fg = hex(bd.bg), hex(bd.fg)
  end
  lay.name = T.layout(tostring(m.author or ""), math.max(20, inner - bw - 6), { size = 11, weight = "medium", lines = 1, pitch = 14 })
  lay.bw = bw
  lay.body = T.layout(LiveChat.plain(m, I.t("livechat.sticker")), math.max(20, inner), { size = 13, lines = MAX_LINES, pitch = 17 })
  local body_h = lay.body.h > 0 and lay.body.h + 2 or 0
  if paid then
    -- a Super Chat / Super Sticker: a card in the colours it was bought with, the amount on a band on top
    local body_c = hex(m.bodyColor)
    local head_c = hex(m.headerColor) or body_c
    lay.card_bg = body_c or c.surface
    lay.card_fg = body_c and text_on(body_c) or c.text
    lay.band_bg = head_c or c.surface_high
    lay.band_fg = head_c and text_on(head_c) or c.text
    lay.amount = T.layout(tostring(m.amount or ""), math.max(20, inner), { size = 11, weight = "bold", lines = 1, pitch = 14 })
    lay.h = 4 + 22 + 6 + 14 + body_h + 10 + 4
  else
    lay.h = 6 + 14 + body_h + 6
  end
  return lay
end

local function draw_badge(lay, x, y)
  D.rect(x, y, lay.bw - 4, 13, lay.badge_bg, 3)
  T.print(lay.badge_text, x + 5, y + 1, 9, "bold", lay.badge_fg)
end

--- one message at y (the layout's top); x and w are the row's
local function draw_row(lay, x, y, w)
  if lay.paid then
    local cx, cy, cw, ch = x + 6, y + 4, w - 12, lay.h - 8
    D.rect(cx, cy, cw, ch, lay.card_bg, 8)
    D.rect(cx, cy, cw, 22, lay.band_bg, 8)
    T.draw_block(lay.amount, cx + 10, cy + 5, lay.band_fg)
    local ny = cy + 28
    local nc = lay.card_fg
    T.draw_block(lay.name, cx + 10, ny, { nc[1], nc[2], nc[3], 0.75 })
    if lay.badge_text then draw_badge(lay, cx + 10 + lay.name.w + 6, ny) end
    T.draw_block(lay.body, cx + 10, ny + 16, lay.card_fg)
  else
    T.draw_block(lay.name, x + 12, y + 6, c.secondary)
    if lay.badge_text then draw_badge(lay, x + 12 + lay.name.w + 6, y + 6) end
    T.draw_block(lay.body, x + 12, y + 22, c.text)
  end
end

local function mode_label(s)
  return I.t(s.mode == "all" and "livechat.all" or "livechat.top")
end

local LC = {}
LC.__index = LC

function LC.new(session)
  local self = setmetatable({}, LC)
  self.name = "livechat"
  self.session = session
  self.follow = true        -- the newest message is kept in view
  self.scroll = 0
  self.view_h = 100
  self.total = 0
  self.rows = {}
  self.version = -1
  self.w = 0
  return self
end

function LC:enter() self.session:set_shown(true) end
function LC:leave() self.session:set_shown(false) end

function LC:update(dt)
  -- the stream went off air (or the video changed): the watch screen stopped the chat, so does this screen
  if self.session.stopped and App.top() == self then App.pop() end
end

--- rows and their heights; the row at the top of the view stays there while the list changes (unless following)
function LC:layout(w)
  local s = self.session
  if self.version == s.version and self.w == w then return end
  local anchor, aoff
  if not self.follow then
    for _, r in ipairs(self.rows) do
      if r.y + r.h > self.scroll then anchor, aoff = r.m, self.scroll - r.y; break end
    end
  end
  self.version, self.w = s.version, w
  local rows, y = {}, 4
  for _, m in ipairs(s.messages) do
    local lay = m._lay
    if not lay or lay.w ~= w then
      lay = build(m, w)
      m._lay = lay
    end
    rows[#rows + 1] = { m = m, lay = lay, y = y, h = lay.h }
    y = y + lay.h
  end
  self.rows = rows
  self.total = #rows > 0 and (y + 4) or 0
  if anchor then
    for _, r in ipairs(rows) do
      if r.m == anchor then self.scroll = r.y + aoff; break end
    end
  end
end

function LC:scroll_by(d)
  local max = math.max(0, self.total - self.view_h)
  self.scroll = U.clamp(self.scroll + d, 0, max)
  self.follow = self.scroll >= max - 2
  App.dirty = true
end

function LC:action(act, kind)
  if kind == "release" then return false end
  local s = self.session
  if act == "b" then App.pop(); return true end
  if act == "x" then
    if s.tokens and s.tokens.all then
      s:set_mode(s.mode == "all" and "top" or "all")
      self.follow = true
      App.dirty = true
    end
    return true
  end
  if act == "a" then
    if s.state == "failed" then s:retry() end
    return true
  end
  if act == "start" then self.follow = true; App.dirty = true; return true end
  if act == "up" then self:scroll_by(-STEP); return true end
  if act == "down" then self:scroll_by(STEP); return true end
  if act == "l2" then self:scroll_by(-(self.view_h - STEP)); return true end
  if act == "r2" then self:scroll_by(self.view_h - STEP); return true end
  return false
end

--- what shows while there is no message: the spinner, the failure with its button, or the one line of the state
local function draw_state(s, y0, y1)
  local cy = (y0 + y1) / 2
  if s.state == "loading" then
    D.spinner(W / 2, cy - 12, 10)
    T.line(I.t("livechat.loading"), 0, cy + 4, W, 12, "medium", c.secondary, "center")
  elseif s.state == "failed" then
    D.icon("cloud_off", W / 2 - 14, cy - 36, 28, c.secondary)
    T.line(I.t("livechat.failed"), 0, cy - 2, W, 13, "medium", c.text, "center")
    T.line("Ⓐ " .. I.t("common.retry"), 0, cy + 18, W, 12, "medium", c.link, "center")
  else
    local key = s:status_key()
    if key then T.line(I.t(key), 0, cy - 6, W, 13, "medium", c.secondary, "center") end
  end
end

function LC:draw()
  local s = self.session
  NavBar.draw(I.t("livechat.title"), mode_label(s))
  local bottom = H - App.bottom_inset()
  local status_h = (#s.messages > 0 and (s.state == "ended" or s.state == "failed")) and STATUS or 0
  local area_top = NavBar.H
  local area_bot = bottom - FOOT - status_h
  local view_h = math.max(20, area_bot - area_top)
  self.view_h = view_h
  self:layout(RW)
  local max = math.max(0, self.total - view_h)
  if self.follow then self.scroll = max else self.scroll = U.clamp(self.scroll, 0, max) end

  if #s.messages == 0 then
    draw_state(s, area_top, area_bot)
  else
    D.clip(0, area_top, W, view_h)
    for _, r in ipairs(self.rows) do
      local ry = area_top + r.y - self.scroll
      if ry + r.h >= area_top and ry <= area_bot then draw_row(r.lay, 0, ry, RW) end
    end
    D.unclip()
    D.scrollbar(W - 3, area_top, view_h, self.scroll, self.total, view_h)
  end

  if not self.follow and #s.messages > 0 then
    local label = I.t("livechat.jumpToLatest")
    local pw = T.width(label, 12, "medium") + 28
    local px, py = (W - pw) / 2, area_bot - 30
    D.rect(px, py, pw, 24, c.chip_sel, 12)
    T.line(label, px + 14, py + 6, pw - 28, 12, "medium", c.chip_sel_text)
  end

  if status_h > 0 then
    local failed = s.state == "failed"
    local text = failed and (I.t("livechat.failed") .. "   Ⓐ " .. I.t("common.retry")) or I.t("livechat.ended")
    T.line(text, 0, area_bot + 4, W, 11, "medium", failed and c.link or c.secondary, "center")
  end

  local fy = bottom - FOOT
  D.rect(0, fy, W, FOOT, c.bg)
  if s.tokens and s.tokens.all then T.line(I.t("livechat.hintMode"), 8, fy + 3, 160, 10, "medium", c.secondary) end
  T.line(I.t("livechat.hintLatest"), 0, fy + 3, W, 10, "medium", c.secondary, "center")
  T.line("Ⓑ " .. I.t("player.hintBack"), W - 168, fy + 3, 160, 10, "medium", c.secondary, "right")
end

return LC
