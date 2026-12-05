-- Replies to one comment (CommentsPanel.openReplies / RepliesView in the PWA; Comments.swift): the comment on top on a tinted
-- background, then its replies, indented.  The first page is asked with the comment's replies token, the next ones with the
-- continuation of the page before, when the list nears its end.  A page that failed gives a line: A asks again.
local theme = require("ui.theme")
local D = require("ui.draw")
local T = require("ui.text")
local NavBar = require("ui.navbar")
local Feed = require("core.feed")
local FeedList = require("ui.feedlist")
local Net = require("core.net")
local I = require("core.i18n")

local c = theme.c
local W, H = theme.W, theme.H
local FOOT = 30           -- the line under the replies: loading, failed, none

local Replies = {}
Replies.__index = Replies

--- thread: the comment (with repliesToken and replyCount) whose replies are shown
function Replies.new(thread)
  local self = setmetatable({ name = "replies", thread = thread, count = 0, busy = false, failed = nil, loaded = false }, Replies)
  self.feed = Feed.new({
    endpoint = "replies",
    fetch_first = function(cb) self:request(thread.repliesToken, true, cb) end,
    fetch_more = function(token, _, cb) self:request(token, false, cb) end,
  })
  -- the comment itself is the first row: it stays while the first page is loading, or after it has failed
  self.feed:set_page({ items = { { type = "comment", comment = thread, kind = "parent" } } })
  self.list = FeedList.new(self.feed, { shoulder_page = true })
  self.feed:reload()
  return self
end

--- one page: `first` asks with the comment's own token, otherwise `token` is a continuation.  The page's replies become feed
--- rows of kind "reply"; the comment comes first on the first page.
function Replies:request(token, first, cb)
  self.busy = true
  self.failed = nil
  Net.post("replies", { token = token, first = first }, function(err, page)
    self.busy = false
    if err then
      self.failed = { token = token, first = first }
      App.dirty = true
      cb(err)
      return
    end
    local items = {}
    if first then
      items[1] = { type = "comment", comment = self.thread, kind = "parent" }
      self.count = 0
    end
    for _, cm in ipairs(type(page) == "table" and page.comments or {}) do
      items[#items + 1] = { type = "comment", comment = cm, kind = "reply" }
      self.count = self.count + 1
    end
    self.loaded = true
    cb(nil, { items = items, continuation = type(page) == "table" and page.continuation or nil })
  end)
end

--- asks again: the first page, or the page whose request failed
function Replies:retry()
  local f = self.failed
  if not f then return end
  self.failed = nil
  if f.first then
    self.feed:reload(true)
  else
    self.feed.continuation = f.token
    self.feed:more()
  end
  App.dirty = true
end

function Replies:action(act, kind)
  if kind == "release" then return false end
  if act == "b" then App.pop(); return true end
  if act == "a" and self.failed then self:retry(); return true end
  return self.list:action(act, kind)
end

function Replies:update(dt) self.list:update(dt) end
function Replies:resume() App.dirty = true end

--- the line under the replies: "loading" while the first page comes, "failed" (A asks again), "none" when there are none
function Replies:foot_kind()
  if self.failed then return "failed" end
  if self.busy and self.count == 0 then return "loading" end
  if self.loaded and self.count == 0 then return "none" end
  return nil
end

local function draw_foot(kind, x, y, w, h)
  if kind == "loading" then
    D.spinner(w / 2 - 56, y + h / 2, 7)
    T.line(I.t("common.loading"), x, y + 9, w, 12, "regular", c.secondary, "center")
  elseif kind == "failed" then
    T.line(I.t("common.error") .. "   Ⓐ " .. I.t("common.retry"), x, y + 9, w, 12, "medium", c.link, "center")
  else
    T.line(I.t("comments.noReplies"), x, y + 9, w, 12, "medium", c.secondary, "center")
  end
end

function Replies:draw()
  NavBar.draw(I.t("comments.repliesTitle"))
  local bottom = H - App.bottom_inset()
  local kind = self:foot_kind()
  local fh = kind and FOOT or 0
  self.list:draw(0, NavBar.H, W, bottom - NavBar.H - fh, true)
  if kind then
    D.rect(0, bottom - FOOT, W, FOOT, c.bg)
    draw_foot(kind, 0, bottom - FOOT, W, FOOT)
  end
end

return Replies
