-- The live chat of a stream on air (LiveChat.swift; the PWA's LiveChat in web/js/08b-watch.js).  A session belongs to one video:
-- it reads the chat tokens, then polls the chat batch after batch (`timeoutMs` says how long to wait).  The watch screen owns
-- the session: it runs while that screen is on the stack (also while the chat screen is on top of it) and stops with the
-- screen, with another video, or when the stream goes off air.  Answers of an older generation (a mode switch, a stop) are
-- dropped.  The session has no drawing: the screens read `messages`, `state` and `mode` and look at `version`.
local Net = require("core.net")

local LiveChat = {}
LiveChat.__index = LiveChat

LiveChat.KEEP = 250           -- the most messages kept (the oldest go first)
LiveChat.MAX_FAILURES = 3     -- failed requests in a row before the chat waits for a retry

local function clock() return love.timer.getTime() end

local function changed(self)
  self.version = self.version + 1
  if App then App.dirty = true end
end

--- removes the messages whose `field` is one of `ids`; returns true when some went
local function drop(list, field, ids)
  if type(ids) ~= "table" or #ids == 0 then return list, false end
  local gone = {}
  for _, id in ipairs(ids) do
    if id ~= nil then gone[id] = true end
  end
  local out = {}
  for _, m in ipairs(list) do
    if not gone[m[field]] then out[#out + 1] = m end
  end
  return out, #out ~= #list
end

--- One session per video.  opts.clock replaces love.timer.getTime (tests).
function LiveChat.new(video_id, opts)
  opts = opts or {}
  local self = setmetatable({}, LiveChat)
  self.videoId = video_id
  self.clock = opts.clock or clock
  self.mode = "top"             -- "top" | "all"
  self.messages = {}            -- oldest first
  self.state = "loading"        -- loading | live | ended | unavailable | failed
  self.tokens = nil             -- {top=, all=} once read
  self.token = nil              -- the token of the next poll
  self.server_ms = nil          -- the wait that the last poll asked for
  self.failures = 0
  self.needs_tokens = true      -- the tokens are read again before the next request
  self.shown = false            -- the chat screen is on top: poll sooner
  self.started, self.stopped, self.busy = false, false, false
  self.gen = 0                  -- answers of an older generation are dropped
  self.due = nil                -- clock time of the next request
  self.version = 0              -- bumped on every change
  return self
end

--- the text of a message as one line: its runs (a channel emoji by its shortcut), or its plain text.  `empty` is what a
--- Super Sticker without text shows.
function LiveChat.plain(m, empty)
  local parts = {}
  if type(m.runs) == "table" and #m.runs > 0 then
    for _, r in ipairs(m.runs) do
      if type(r) == "table" then
        if r.emoji ~= nil then parts[#parts + 1] = tostring(r.emoji)
        elseif r.text ~= nil then parts[#parts + 1] = tostring(r.text) end
      end
    end
  else
    parts[1] = tostring(m.text or "")
  end
  local s = table.concat(parts)
  if s == "" and m.kind == "superSticker" then s = empty or "" end
  return s
end

function LiveChat:last_message()
  return self.messages[#self.messages]
end

--- the key of what the chat says while it has no message to show (nil when it has some)
function LiveChat:status_key()
  if #self.messages > 0 then return nil end
  if self.state == "loading" then return "livechat.loading" end
  if self.state == "unavailable" then return "livechat.unavailable" end
  if self.state == "failed" then return "livechat.failed" end
  if self.state == "ended" then return "livechat.ended" end
  return "livechat.empty"
end

function LiveChat:start()
  if self.started or self.stopped then return end
  self.started = true
  self:fetch_tokens()
end

--- the chat ends: no more requests, and the answers still on their way are dropped
function LiveChat:stop()
  self.stopped = true
  self.gen = self.gen + 1
  self.busy = false
  self.due = nil
end

--- the chat screen is (or is no longer) on top: the wait is measured again with the new interval
function LiveChat:set_shown(on)
  on = on and true or false
  if self.shown == on then return end
  self.shown = on
  if self.due then self.due = self.clock() + self:delay() / 1000 end
end

--- Top chat / Live chat: the messages are read again in the other mode
function LiveChat:set_mode(m)
  if m == self.mode or self.state == "unavailable" or self.stopped then return end
  self.mode = m
  self.messages = {}
  self.state = "loading"
  self.failures = 0
  self.gen = self.gen + 1
  self.busy = false
  self.due = nil
  local t = self.tokens and self.tokens[m]
  if t then
    self.token = t
    self.needs_tokens = false
    self:poll()
  else
    self.needs_tokens = true
    self:fetch_tokens()
  end
  changed(self)
end

--- asks again after the chat failed (the button A of the chat screen)
function LiveChat:retry()
  if self.state ~= "failed" or self.stopped then return end
  self.failures = 0
  self.state = "loading"
  self.gen = self.gen + 1
  self.busy = false
  self.due = nil
  self:fetch_tokens()
  changed(self)
end

--- runs the request that is due (the watch screen calls this every frame while it is on the stack)
function LiveChat:update()
  local due = self.due
  if not due or self.stopped or self.clock() < due then return end
  self.due = nil
  if self.needs_tokens then self:fetch_tokens() else self:poll() end
end

function LiveChat:fetch_tokens()
  if self.busy or self.stopped or self.state == "ended" or self.state == "unavailable" then return end
  self.busy = true
  local g = self.gen
  Net.get("livechat/info", { v = self.videoId }, function(err, res)
    self:on_tokens(g, err, res)
  end)
end

function LiveChat:on_tokens(g, err, res)
  if g ~= self.gen or self.stopped then return end
  self.busy = false
  if err then return self:failed() end
  local t = type(res) == "table" and res.tokens or nil
  if type(t) ~= "table" or type(t.top) ~= "string" or t.top == "" then
    -- no chat: the video is not on air, the chat is off, or it is a replay
    self.tokens = nil
    self.state = "unavailable"
    changed(self)
    return
  end
  self.tokens = t
  self.needs_tokens = false
  -- without a Live chat token YouTube gave, the chat is read in Top chat
  if self.mode == "all" and type(t.all) ~= "string" then self.mode = "top" end
  self.token = (self.mode == "all") and t.all or t.top
  self:poll()
  changed(self)
end

function LiveChat:poll()
  if self.busy or self.stopped or not self.token then return end
  if self.state ~= "loading" and self.state ~= "live" then return end
  self.busy = true
  local g, token = self.gen, self.token
  Net.post("livechat", { token = token }, function(err, page)
    self:on_poll(g, err, page)
  end)
end

function LiveChat:on_poll(g, err, page)
  if g ~= self.gen or self.stopped then return end
  self.busy = false
  if err or type(page) ~= "table" then return self:failed() end
  self.failures = 0
  self.server_ms = type(page.timeoutMs) == "number" and page.timeoutMs or nil
  local dirty = false
  if self.state == "loading" then self.state = "live"; dirty = true end
  local removed
  self.messages, removed = drop(self.messages, "id", page.removedIds)
  dirty = dirty or removed
  self.messages, removed = drop(self.messages, "authorId", page.removedAuthorIds)
  dirty = dirty or removed
  if type(page.messages) == "table" and #page.messages > 0 then
    local have = {}
    for _, m in ipairs(self.messages) do
      if m.id ~= nil then have[m.id] = true end
    end
    for _, m in ipairs(page.messages) do
      if type(m) == "table" and not (m.id ~= nil and have[m.id]) then
        if m.id ~= nil then have[m.id] = true end
        self.messages[#self.messages + 1] = m
        dirty = true
      end
    end
  end
  local extra = #self.messages - LiveChat.KEEP
  if extra > 0 then
    local kept = {}
    for i = extra + 1, #self.messages do kept[#kept + 1] = self.messages[i] end
    self.messages = kept
    dirty = true
  end
  if type(page.continuation) ~= "string" or page.continuation == "" then
    -- no poll after this one: the chat has ended
    self.state = "ended"
    self.due = nil
    changed(self)
    return
  end
  self.token = page.continuation
  if dirty then changed(self) end
  self:schedule(self:delay())
end

--- a request failed: the tokens are read again and the poll is tried once more, a little later.  After a few failures in a row
--- the chat waits for a retry.
function LiveChat:failed()
  self.failures = self.failures + 1
  self.needs_tokens = true
  if self.failures >= LiveChat.MAX_FAILURES then
    self.due = nil
    self.state = "failed"
    changed(self)
    return
  end
  self:schedule(2000 * self.failures)
end

--- ms: the wait before the next request
function LiveChat:schedule(ms)
  if self.stopped then return end
  self.due = self.clock() + ms / 1000
end

--- the wait between two polls, in ms: what YouTube asks (10 s when it says nothing) kept within 1.5 s ... 10 s, then at most
--- 3 s while the chat screen is shown and 8 s otherwise
function LiveChat:delay()
  local server = self.server_ms or 10000
  local base = math.min(math.max(server, 1500), 10000)
  return math.min(base, self.shown and 3000 or 8000)
end

return LiveChat
