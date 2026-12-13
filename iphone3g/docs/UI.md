# PodTube for iPhone 3G: the user interface

Phase 1 is audio only (see PLAN.md, decision 6), and phase 2 adds the video picture on the watch page. Everything
here is Objective-C, MRC, iOS 4.2 APIs: no UIRefreshControl, UICollectionView, UIAppearance, UITabBarController
containment, `viewDidLayoutSubviews`, `onTintColor`, NSJSONSerialization, object literals or ARC. The look follows
the original app (`podtube-ios12`: `Theme.swift`, `Chrome.swift`, `Components.swift`, `WatchHeader.swift`,
`LibraryViewController.swift`) as far as iOS 4 allows. The approximations are listed at the end.

## Root screen: top bar, four tabs, tab bar

`PTRootController` is a plain view controller (not a UITabBarController: iOS 4's tab bar cannot be themed). It
lays out three things under the status bar (black, `UIStatusBarStyleBlackOpaque`):

- the top bar, `PTTopBar` (44 points): the red play mark and the wordmark PodTube at the left; at the right the
  cast-like icon (it opens the settings, there is no casting here; on the library tab it is the gear) and the
  search icon (it pushes the search screen on the selected tab);
- the selected tab's navigation controller (one per tab, `UINavigationController`, bar hidden on the root screen);
- the tab bar, `PTTabBar` (49 points): ホーム / ショート / 登録チャンネル / マイページ, the original's icons, filled
  when selected. A tap on the selected tab goes back to the top (or pops to the root screen).

The mini player (`PTMiniPlayer`) sits above the tab bar. Tabs are swapped by hand: the old tab's top screen gets
viewWillDisappear/viewDidDisappear, the new one viewWillAppear/viewDidAppear (`appearTop`).

| Tab | Class | What it shows |
|---|---|---|
| 0 ホーム | `PTHomeController` | The server's home feed (`homeSeen:fresh:NO`, sending the last 50 watched ids as "seen"). Pull down to refresh, infinite scroll. |
| 1 ショート | `PTShortsController` | The Shorts of the home feed (their shelves and the videos marked as Shorts), as tall 9:16 cards. A tap opens the normal watch page. Pages are asked for while the list is still empty. |
| 2 登録チャンネル | `PTSubscriptionsController` | A strip of the subscribed channels' avatars (`PTStripView`, a tap opens the channel), and the latest videos of those channels (the server's `subsfeed`, newest first). Asked again when the set of channels changed. |
| 3 マイページ | `PTLibraryController` | No sign-in. A profile block (ゲスト, "stored on this iPhone"), the watch history as a shelf of the 10 newest (150×84 thumbnails) with すべて表示, and four rows: 履歴 / 後で見る / 登録チャンネル (each a list screen) and 設定 (the settings). |

A pushed screen (channel, playlist, comments, search, settings, a library list) shows its navigation bar with the
back arrow and keeps the tab bar. The watch page is full screen: no top bar, no tab bar.

## Screens

| Screen | Class | What it does |
|---|---|---|
| video cards | `PTRowView`, `PTRowCell` | One opaque view draws each row. A video is a full-width card: the 320×180 thumbnail (duration box, LIVE in red, red progress line), the channel's avatar (36 points, round), the title (two lines), the meta line (channel · views · age) and a ⋮ button. A Short is a tall card (96×171 thumbnail, the title beside it). |
| card menu | `PTFeedController` | ⋮ opens an action sheet: 後で見る (or 後で見るから削除), and 共有（リンクをコピー） (copies the watch link, with a short confirmation). |
| search | `PTSearchController` | A search bar as the table header. Recent searches, suggestions while typing, then results (videos, channels, playlists, paged). A pasted YouTube link opens its video, channel or playlist directly (`PTLinkParser`). |
| watch page | `PTWatchController` (pushed) | See "Watch page" below. |
| comments | `PTCommentsController` (pushed) | The comments of the video, paged (continuation). A comment: avatar, author · age, the text (6 lines at most), likes and replies. Opened from the comments card. |
| channel | `PTChannelController` (pushed) | Header (avatar, name, subscribers · videos), the 登録チャンネル pill (white; 登録済み grey; local), a segmented control 動画 / 再生リスト, the rows of the tab (paged). |
| playlist | `PTPlaylistController` (pushed) | Title, owner · count, a white すべて再生 pill (the videos loaded so far become the queue), the rows. |
| library list | `PTLibraryListController` (pushed) | 履歴, 後で見る or 登録チャンネル from マイページ. 編集 deletes several; swipe deletes one; 消去 (the last row) clears the list. |
| settings | `PTSettingsController` (pushed) | サーバー URL and アクセスキー (secure field; only "設定済み" is shown, never the key), 言語, コンテンツの地域, 映像を再生する (a red `PTToggle`, default on: off = audio only), 履歴を保存しない (a red `PTToggle` in the Data section, the original's "Pause history"; persisted, default off = recording on), the cache and history clearing, 接続診断 (`PTSelfTest`), version and build. |
| mini player | `PTMiniPlayer` | 44-point bar above the tab bar while audio is loaded and no watch page is on screen: thumbnail, title, play/pause, close. A tap opens the watch page of the current video. |

## Watch page

The page follows the original's watch page (screenshots in the original's docs/screens.jpg), top to bottom:

1. **The video** (320×180, on top; `PTPlayer` places the movie's view there while the video plays, else the
   artwork). Over it: a chevron-down at the top left (leaves the page; it fades with the transport: hidden about 3 s into playback, shown on a tap on the picture and while paused, buffering or ended), a 音声のみ badge at the top right when the
   video is wanted but not playing (tap: try the video again), the play/pause and the ±10 s buttons in the middle,
   and a dark band at the foot with the time (1:05 / 3:33) and the red seek bar (`PTSeekBar`, drawn; it seeks on
   release). 全画面 (fullscreen) at the band's right while the picture shows.
   Fullscreen turns with the device (`PTFullscreen`). The picture moves into a black cover over the window, laid out
   480 x 320 and turned against the device: the window itself stays portrait, and the movie's view only changes superview
   (no reload). A turn to landscape while the picture plays goes full screen; a turn to portrait leaves it, at the same
   position, still playing. The fullscreen button toggles it: in portrait it opens landscape right (the original's
   default), or turned to the device if the device is held sideways. The status bar is hidden in full screen. Face up or
   down, upside down and unknown do not count. The chevron is hidden in full screen. Rotating on the other screens does
   nothing.
2. Status (an error, a retry or the settings button) when there is one.
3. **Title** (bold 17, two lines), then the **meta line** (views · date) and もっと見る / 閉じる (opens the
   description under the meta line).
4. **Pills** in a row (it scrolls sideways): 👍 likes count and 👎 (one pill; shown, not changed: the app has no
   sign-in), 共有 (copies the watch link, with a confirmation), 後で見る / 後で見る済み (the watch-later list).
5. **Channel row**: avatar, name, subscribers, and the **チャンネル登録** pill (white, black text) which becomes
   登録済み (grey) when subscribed. Both are local (`PTLibrary`). A tap on the row opens the channel page.
6. **Comments card** (when the video has comments): コメント and the count, the first comment (avatar, two
   lines), a chevron. A tap opens the comments screen. The first comment is one request (the watch page's
   comments token).
7. **次の動画** (bold 16) with 自動再生 and a red `PTToggle` (autoplay, the same setting as before).
8. **The related videos** as cards (a tap plays the video in this page).

The page's audio and video are the same `PTPlayer` as before: the picture is used only while this page shows its
video; leaving the page (or the app going to the background) returns to audio. `PTNowPlaying` still owns the
queue, the up-next list and the history.

## Navigation

```
root: top bar + tab bar; tabs 0-3 (see the table above)
  video card          -> watch page (pushed, full screen)
  channel avatar/row  -> channel page (pushed)
  playlist row        -> playlist page (pushed)
  ⋮ on a card         -> action sheet (later, copy link)
  search icon         -> search (pushed on the selected tab)
  cast icon / gear    -> settings (pushed)
  マイページ: history shelf -> watch page; すべて表示 and 履歴 -> history list;
              後で見る -> watch-later list; 登録チャンネル -> channel list; 設定 -> settings
  watch page: chevron -> back; comments card -> comments; channel row -> channel page;
              related card -> plays here
  mini player (watch page not on screen) -> tap -> watch page of the current video
```

## Storage

Plists in `…/Library/Application Support/com.podtube.iphone3g/` (`PTLibrary`): `history.plist`, `watchlater.plist`,
`channels.plist` (the subscribed channels: id, name, avatar). The app is not sandboxed (installed in
`/Applications`), so the path is the user's Application Support folder. The bundle is never written to. The access
key stays in PTSettings (NSUserDefaults, or the provisioning file).

## Account (Google sign-in)

Sign-in is the device-code flow that the server runs (`auth/device`, `auth/poll`). The app never sees the Google password.

- マイページ has the account block on top, and Settings has the account section first. A guest sees the sign-in; a signed-in user sees the name and the sign-out.
- The sign-in screen (`PTSignInController`) shows the code, the page to type it on (as text, with a copy button), and waits. It polls at the server's interval, backs off on `slow_down`, and ends at approval, refusal, or expiry. Leaving the screen stops the polling; coming back polls again.
- Tokens: `Application Support/com.podtube.iphone3g/account.plist`, mode 0600. There is no keychain on the fake-signed build. The tokens are never logged. Sign-out deletes the file and revokes the refresh token at Google (best effort).
- While signed in, the account is used for: the home recommendations (the token goes with the home request), the likes (the watch page's like and dislike pills), the subscriptions (the subscribe pills on the watch and channel pages), Watch later, and the account's channels (merged into 登録チャンネル at sign-in). A refused write puts the local state back and shows a toast (`account.actionFailed`).
- History: a play sends `acct/track/start` and, when it stops or ends, `acct/track/end` (only for at least 5 s watched). A guest sends nothing. The Settings switch 履歴を保存しない (`PTSettings historyPaused`, NSUserDefaults `PTHistoryPaused`, default off) stops both calls, as the original's "Pause history" does: while it is on, no `acct/track` start or end is sent, and no local history is written (the play entries, the positions, the titles filled in, the recent searches). It is kept across launches; `ctl.py historyoff on|off` sets the same switch.
- The lists are the account's when signed in: 履歴 and 後で見る (the menu and the shelf on マイページ), 高く評価した動画, and 再生リスト. They are read with `acct/browse` (see the Home section below). Signed out, or in the demo, 履歴 and 後で見る are this device's lists (PTLibrary), and 高く評価した動画 and 再生リスト say that a sign-in is needed.
- The first load of Home and Shorts waits for the account: the saved sign-in is restored at launch (before the first screen), its token is refreshed first if it has to be, and then the feed is asked for with the token. A failed refresh, or no answer within 6 s, gives the guest feed. The log says `PTHOME first load as account|guest (reason)` (reasons: token, refreshed, guest, demo, refresh failed, timeout). `state` shows the mode as `homeMode`.
- The feeds follow the account: Home and Shorts load again when the mode the account gives changes (a sign-in, a sign-out, the demo, a token that comes back after a fallback); 登録チャンネル loads again on any account change; マイページ's account block and profile card follow it while the page is on screen.
- A sign-out in the demo only leaves the demo; the saved sign-in is kept.
- The demo (debug only, see the command table) is for screenshots: no account requests are made.

## Home: avatars, the seen list, refresh, the lists (2026-12-13)

- Channel avatars. A video row takes its channel's icon from the feed when the feed has one. Otherwise it takes it from the
  channel directory (`PTChannelDirectory`: name to id and icon, learnt from the subscriptions, the history, and every item
  that carries an icon; 800 channels at most, kept in `channel_directory.plist`). A shown row that still has no icon is
  asked about its video (`owner?v=`): two requests at a time, the newest row first. A request that fails, or an answer
  without an icon, is tried again after 120 s. The icon is drawn when it arrives. A Short has no channel line, so it has
  no icon.
- The seen list (`PTHomeSeen`, `home_seen.plist`, 600 videos at most): a video is seen when its row's cell is about to
  show. Every home request sends the seen ids (then the ids of the local history) as `seen`. A pull-to-refresh also sends
  `fresh: true`: a guest gets a new visitor id, and the server moves the seen videos behind the new ones, reading up to
  three more pages when fewer than 12 are new. The first load and the reloads on a mode change send `fresh: false`.
- The log after each refresh: `PTHOME refresh: top10 changed N of 10, shown before M of 10` (N: the first ten videos that
  were not in the previous first ten; M: how many of the new first ten the app had seen). `state` has `homeTop10`,
  `homeSeen`, and `homeDisplayed` (the rows whose cells were about to show).
- The account lists: `acct/browse` with FEhistory, VLWL, VLLL, and FEplaylist_aggregation (the pages the PWA and the
  original use). A list loads when it appears; scrolling to its end reads the next page with the account's continuation
  (the `tv` endpoint, which sends the token). A list that the account cannot read shows its error with a retry button.
- The history shelf on マイページ shows the first ten items of FEhistory when signed in; signed out or in the demo it shows
  this device's history.

## Memory and performance

- Full-width thumbnails are decoded at exactly 320×180 (PTImageCache), Shorts at 96×171, the card avatars at 36,
  the comment avatars at 32, the channel avatars at 48, the strips' thumbnails at 150×84 and avatars at 56. All
  are opaque bitmaps; the cell draws its text in drawRect: (no UILabels, no shadows, no masks, no cornerRadius on
  scrolling content). The pills and the card backgrounds are stretchable images made once (`PTTheme pillWhite`,
  `pillSurface`, `cardSurface`).
- Images are requested only for visible rows, and only while the table is not moving. A request for a row that
  scrolls away is cancelled. A card's thumbnail is 230 KB decoded, so the rows more than 8 rows beyond the screen
  drop their thumbnail and avatar as the list scrolls (`releaseFarImages`); they are asked for again when they
  come back. The PTImageCache memory cache stays at about 3 MB.
- At most 200 rows per list (`PT_FEED_MAX_ROWS`). After that the list stops loading more and says so; pull to
  start over.
- Memory warnings: `PTAppDelegate` purges the image cache and the icon cache, closes idle connections, and each
  list releases its views in `viewDidUnload` (its rows stay until replaced).
- The table keeps a 44-point bottom inset while the mini player shows.

## Debug control (device tests)

Off by default. It runs only when the provisioning file says `debug` = true:

```
/var/mobile/Library/com.podtube.iphone3g/config.plist
    server, key, selftest, debug (boolean)
```

With `debug` on, `PTDebugControl` checks `…/com.podtube.iphone3g/cmd/` every 0.5 s. Each `*.txt` file that
ends with a newline is read in name order, deleted, and run (one command per file; the rest of the line is
one argument). Results go to the log as `PTCTL …` (`syslog --grep PTCTL`) and to `…/shots/`.

| Command | Effect |
|---|---|
| `shot NAME` | the key window, rendered with `renderInContext:` at 320×480, to `shots/NAME.png` |
| `tab N` | select tab 0–3: 0 ホーム, 1 ショート, 2 登録チャンネル, 3 マイページ |
| `open watch ID` | push the watch page of a video (it plays) |
| `open channel ID` / `open playlist ID` | push a channel or playlist page |
| `open search TEXT` | push the search screen on the selected tab and search (or open the link) |
| `open settings` | push the settings on the selected tab |
| `open signin` | push the sign-in screen: it asks the server for a code and polls until the account approves, refuses, or the code expires (leaving the screen stops the polling). Nothing is signed in unless the account approves it |
| `signinsim` | on the sign-in screen on top: the success path of an approval, with demo data (PTAccount simulateSignIn: the demo overlay, then the demo answers a moment later). No token is saved and no request is made, so a saved sign-in is untouched. The screen pops itself, as after a real approval |
| `open list history\|later\|liked\|playlists\|channels` | push a list of the マイページ menu, opened as the menu opens it: history and later are the account's when signed in, this device's when signed out; liked and playlists are the account's (signed out, they say that a sign-in is needed); channels is the local list |
| `refreshhome` | a pull-to-refresh of the Home feed (the same as the user's pull: the seen list is sent, and `fresh` is set; the log has `PTHOME refresh: top10 changed N of 10`) |
| `historyoff on\|off` | sets the Settings switch 履歴を保存しない (persisted across launches; default off = recording on). on: no `acct/track` start or end is sent and no local history is written; each skipped call is logged (`PTACCOUNT track start\|end skipped (history paused)`) and counted (`trackSkipped`). A test that turns it on must turn it off again |
| `locksim [SEC]` | the lock as the app sees it, with no lock: the movie hands over to the audio now (`PTVIDEO lock: to audio at X s`), and the app is active again SEC seconds later (6 by default), when the picture comes back if the watch page still shows the video (`PTVIDEO unlock: to video at X s`). The hand-off does not depend on multitasking: the phone has none |
| `back` | pop the selected tab once |
| `scroll DY` | scroll the top-most visible scroll view by DY points |
| `tap ROW` | select row ROW of the visible table (section 0) |
| `tappicture` | the picture's tap on the watch page on screen: the same toggle of the transport as a finger on the picture (logs `PTCONTROLS show|hide (tappicture)`, and the hit-test view at the picture's top right: `tap catcher` when the catcher is above the movie) |
| `tapplay` | the play button's action on the watch page on screen (as a finger on it): play or pause |
| `closemini` | the mini bar's × (as a finger on it): the playback stops, the bar goes, and the watch pages of that video leave the stacks (logs `PTMINI close (closemini)`) |
| `demoaccount on` / `demoaccount off` | the debug demo account: a demo name and three demo channels, no account requests, memory only (not kept after a restart). Off removes the demo channels. The state JSON shows `account` {signedIn, demo} |
| `play` / `pause` / `seek SEC` | the player (video or audio, through `PTPlayer`) |
| `videomode on` / `videomode off` | the Settings switch 映像を再生する (off takes the picture away at once) |
| `fullscreen on` / `fullscreen off` | the picture full screen or back (`PTFullscreen`; on needs the picture on the watch page) |
| `orient portrait\|left\|right` | a device turn through the same code as a real one (settled 0.4 s after the last turn). `left` is the device turned with its home button on the right (UIDeviceOrientationLandscapeLeft): the full screen picture turns clockwise, +90 degrees; `right` turns it -90. Only the watch page reacts. The state has `orientation`, `fullscreen` and `fullscreenAngle` |
| `tapfullscreen` | the fullscreen button's action, as a finger's touch (the watch page must be on screen) |
| `state` | write `shots/state.json`: tab, view-controller stack, audio state, time, duration, buffered, error, the current entry, rows, offset, resident memory, `account` {signedIn, demo}, `homeMode` (`account`, `guest`, or `none`: the mode of the last home request), and, when a watch page is on screen, `controlsVisible` (the transport) and `chevronVisible` (the chevron, which goes with the transport); `homeAvatars` {videos, shown, withAvatar}: the video rows, the rows that were shown, and the shown ones with an icon; `channelLookups` {sent, ok, none, error, pending, running}: the owner lookups; `channelDirectory`: the channels known; `homeSeen`, `homeTop10`, `homeDisplayed`: the seen list, the first ten ids of the last home page, and the rows whose cells were about to show; `accountLists` {history, later, liked, playlists}: the items of each list's first page; `accountIds`: their ids, in order; `shelf`: the items of the account's history shelf (0 when signed out or in the demo, where the shelf shows this device's history); `historyPaused` (the Settings switch: true = nothing is recorded), `trackStarts`, `trackEnds`, `trackSkipped`: the track calls since launch |

`tools/ctl.py` (stdlib only) sends commands from the PC over AFC2 (it needs the jailbreak, like
`dev.py deploy`):

```
python -I iphone3g\tools\ctl.py tab 0 --shot home
python -I iphone3g\tools\ctl.py open watch dQw4w9WgXcQ --shot watch
python -I iphone3g\tools\ctl.py state                  # prints state.json
python -I iphone3g\tools\ctl.py back --shot after-back --udid <UDID>
```

The app runs as `mobile`, so the folders it writes in must belong to `mobile`. A folder that `dataput` or
`ctl.py` created over AFC2 belongs to root; fix it once with
`python -I iphone3g\tools\dev.py sh "chown -R mobile /var/mobile/Library/com.podtube.iphone3g"`.
Until then the app cannot delete a command file, so it runs each one only once (by file name) and `ctl.py`
times out with that hint.

Options: `--shot NAME` pulls `shots/NAME.png` into `iphone3g/shots/` (git-ignored) after the command;
`--state` also prints the state; `--wait SEC` (default 30) for the app to take the command. The tool exits
1 with a message when the app does not pick the command up (usually debug is off, or PodTube is not
running). It deletes its own unread command files on timeout.

## Tour for a device check

The orchestrator can walk every screen with (the tour starts from a fresh launch, on the home tab):

```
ctl.py tab 0 --shot 01-home
ctl.py scroll 600 --shot 02-home-scrolled
ctl.py tab 1 --shot 03-shorts
ctl.py tab 2 --shot 04-subscriptions
ctl.py tab 3 --shot 05-library
ctl.py open list history --shot 06-history-list
ctl.py back
ctl.py open list later --shot 07-watch-later
ctl.py back
ctl.py open settings --shot 08-settings
ctl.py back
ctl.py open search 猫 --shot 09-search-results
ctl.py back
ctl.py tab 0
ctl.py open watch <videoId> --shot 10-watch
ctl.py scroll 500 --shot 11-watch-scrolled
ctl.py state
ctl.py back
ctl.py open channel <channelId> --shot 12-channel
ctl.py back
ctl.py open playlist <playlistId> --shot 13-playlist
ctl.py back
```

## Approximations (iOS 4 and the 3G)

- **Chips** (すべて / 音楽 / ゲーム …) are not shown: the server's home response has no chips, so the row is
  left out (the original reads them from YouTube). A server change would be needed.
- **Fonts**: iOS 4 has no medium weight, so titles are bold 14 (cards) and the Japanese text uses the system
  face (Hiragino W3/W6), not the original's 15 medium.
- **Likes and the dislike**: the counts are shown, the buttons do nothing (no sign-in). 共有 copies the link instead
  of opening the share sheet (UIActivityViewController is iOS 6).
- **Downloads and sign-in** are not in this app (phase 1-2 scope).
- **Cast**: the cast-like icon opens the settings (no AirPlay/route picker on this app).
- **Shorts** are a list of tall cards, not the full-screen swipe feed (the 3G cannot swipe-play them well). A
  tap plays the Short on the normal watch page.
- **Pulled screens** use the system navigation bar (a black bar with the back arrow) instead of the original's
  custom one: iOS 4 has no barTintColor and no bar background images. The root's top bar is the custom one.
- **Switches** are drawn (`PTToggle`, red); the segmented controls of the channel and the settings stay the iOS 4
  style (no tint on iOS 4).
- **The seek bar** is drawn (`PTSeekBar`): the iOS 4 slider cannot be tinted red.
- **Comments** show the first page on the card (one request) and the list pages after that (continuation).

## Changes of 2026-12-12 (device-checked; see PLAN.md, the last section)

Appearance: a pushed screen of the selected tab gets viewWillAppear before it appears and viewDidAppear after it
(`PTRootController`, the navigation delegate; the view is loaded first). The tabs' root screens still get `appearTop`.
Screens that load in viewDidAppear (comments, settings) therefore load on the 3G. Channel and playlist load in viewDidLoad.

Watch page:
- The picture and its transport (`videoArea`) are pinned at the top of the screen, above the list. The list's top
  inset is the picture's height (`PTFeedController topInset`, overridden by the watch page). The header (title, pills,
  channel row, comments card, autoplay row) starts below the picture and scrolls under it. The movie's view goes into
  the pinned area.
- The autoplay row: 次の動画 at the left, 自動再生 (`watch.autoplayToggle`) and the toggle at the right. The toggle is
  ON by default (a choice saved by an earlier build is reset once). The choice is written at once.
- When the related list is empty (a Short has none), the server's autoplay candidate is the next video.
- The page's video is wanted only while the page is on screen. `setOnScreen:` is the single switch: the root calls it
  when the watch page becomes the top of the selected tab, and when it stops being the top (another screen pushed over
  it, another tab, the app in the background). On: the mini bar hides and the video starts if nothing plays it. Off: the
  video goes to audio at its position and the mini bar shows it.
- The comments card opens the comments screen (also `ctl.py comments`).

Navigation:
- A watch page that is already in the stack is reused by PTRouter (its fields change, the stack pops to it).
- A tap on the selected tab (the tab bar, or `ctl.py tab N` for the current tab) pops that tab to its root and scrolls the
  root to the top. `ctl.py tab N` takes the animation off (screenshots).
- The mini bar opens the watch page that is in a stack (its tab is selected and the stack pops to it), else a new one.

Other screens:
- Channel: the header (name, subscribers, avatar, subscribe pill) and the 動画 / 再生リスト segments. The first page is
  the 動画 tab (channeltab); when that tab is empty the channel's home page is shown.
- Playlist: title, owner and count, すべて再生, the rows. Both answer a missing object with a retry, not an empty list.
- Settings: the access-key row shows the state (config.plist, 設定済み or 未設定) over the field, while the field is
  empty and not being edited.
- Shorts: up to four home pages are asked for while the list has fewer than 24 Shorts.
- History: each entry keeps its channel's avatar (new entries only).

Debug control (additions): `comments` (the comments screen of the watch page on top); `tab N` is a tap (see above).
