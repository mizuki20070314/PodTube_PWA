# PodTube for iPhone 3G: the user interface

Phase 1 is audio only (see PLAN.md, decision 6). Everything here is Objective-C, MRC, iOS 4.2 APIs
(no UIRefreshControl, UICollectionView, UIAppearance, NSJSONSerialization, object literals, ARC).
The look follows the original app's dark theme (`podtube-ios12`, `Theme.swift`); the flows follow its
screens. Video picture, PiP, AirPlay, iPad layouts, Shorts swiping, live chat, downloads and sign-in are
left out.

## Screens

Tab bar (`PTRootController`, a `UITabBarController`): ホーム / 検索 / ライブラリ / 設定. Each tab is a
`UINavigationController` with a black bar. Tapping the selected tab again pops to its root, or scrolls the
list to the top.

| Screen | Class | What it does |
|---|---|---|
| ホーム | `PTHomeController` | The server's home feed (`homeSeen:fresh:NO`, sending the last 50 watched ids as "seen"). Pull down to refresh (manual header, `PTPullHeader`), infinite scroll through the continuation. |
| 検索 | `PTSearchController` | A search bar as the table header. Recent searches (last 20), then suggestions while typing (300 ms debounce), then results (videos, channels, playlists, paged). A pasted YouTube link opens its video, channel or playlist directly (`PTLinkParser`); `@handle` and `/c/` links are resolved on the server (`resolveURL`). |
| ライブラリ | `PTLibraryController` | One list at a time, chosen by a segmented control: 履歴 (last 200, with a red resume line), 後で見る, チャンネル. Swipe to delete or 編集 to delete several; 消去 clears the list. Stored on the device (see below). |
| 設定 | `PTSettingsController` | サーバー URL and アクセスキー (secure field; only "設定済み" is shown, never the key), 言語 (日本語 / English), コンテンツの地域, 映像を再生する (switch, default on: off = audio only), 画像キャッシュを消去, 視聴履歴を消去, 接続診断 (`PTSelfTest` step by step), version and build. Values set by `config.plist` are read-only. |
| watch page | `PTWatchController` (pushed) | Artwork 320×180, transport: −10 s, play/pause (a spinner while loading or buffering), +10 s, a slider (seeks on release), elapsed and remaining times, inline status and errors with a retry button (アクセスキー → opens 設定; 端末の時刻 and bot check have their own text). Title, views · date, 後で見る, the channel row (avatar, name, subscribers; tap → channel page), the description (3 lines, 続き), a 次の動画を自動再生 switch, and 関連動画 (the rows). Tapping a related video plays it in this page. **Video (phase 2):** while this page shows its video and the phone can play it, the movie's picture covers the artwork (the same transport drives it, its own controls are off); 全画面 (bottom right) opens the movie full screen. When the picture is not available the artwork stays and a 音声のみ badge (top left) says so; tapping the badge tries the video again. The picture goes back to audio when the page leaves the screen or the app goes to the background (see docs/PLAN.md, "Playback"). |
| channel page | `PTChannelController` (pushed) | Header (avatar, name, subscribers · video count, 登録 / 登録済み, which is local), a segmented control 動画 / 再生リスト, the rows of the tab (paged). |
| playlist page | `PTPlaylistController` (pushed) | Title, owner · count, すべて再生 (the videos loaded so far become the queue), the rows (a tapped video opens its watch page with the playlist, so the queue continues). |
| mini player | `PTMiniPlayer` | 44-point bar above the tab bar while audio is loaded and no watch page is on screen: thumbnail, title, play/pause, close. Tapping the bar opens the watch page of the current video. |

Rows (`PTRowCell` / `PTRowView`, model `PTListRow`): one opaque view draws everything (no UILabels, no
shadows, no masks). Videos and playlists: 120×68 thumbnail with the duration box (LIVE in red), title (2
lines), meta line (channel · views · age). Channels: 48×48 avatar, name, subscribers. Search suggestions
and recent searches: a text row with an arrow or a clock. Feed text items: a section header.

## Navigation

```
tab: ホーム / 検索 / ライブラリ / 設定  (UINavigationController each)
  list row, video   -> watch page (pushed; the tab bar is hidden there)
  list row, channel -> channel page (pushed)
  list row, playlist-> playlist page (pushed)
  watch page, related video -> plays in the same page
  watch page, channel row   -> channel page
  watch page, status "設定を開く" -> settings (pushed)
mini player (watch page not visible) -> tap -> watch page of the current video
```

The watch page's audio is `PTAudioPlayer` (one shared player) driven by `PTNowPlaying`, which also owns:
the queue (a playlist), the up-next list (the related videos), autoplay (when a video finishes, the next
one plays, default on), the resume position, the history entry of a video that starts, and the remote
control (lock screen and headphones: play, pause, toggle, next, previous).

## Storage

Plists in `…/Library/Application Support/com.podtube.iphone3g/` (`PTLibrary`): `history.plist`,
`watchlater.plist`, `channels.plist`. The app is not sandboxed (installed in `/Applications`), so the
path is the user's Application Support folder. The bundle is never written to. The access key stays in
PTSettings (NSUserDefaults, or the provisioning file).

## Memory and performance

- At most 200 rows per list (`PT_FEED_MAX_ROWS`). After that the list stops loading more and says so;
  pull to start over.
- Images are requested only for visible rows, and only when the table has stopped moving. Requests for
  rows that scroll away are cancelled. Thumbnails are 120×68 (watch artwork 320×180, avatars 48×48,
  rounded once).
- Memory warnings: `PTAppDelegate` purges the image cache and the icon cache, closes idle connections,
  and each list releases its views in `viewDidUnload` (its rows stay until replaced).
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
| `tab N` | select tab 0–3 |
| `open watch ID` | push the watch page of a video (it plays) |
| `open channel ID` / `open playlist ID` | push a channel or playlist page |
| `open search TEXT` | select the search tab and search (or open the link) |
| `back` | pop the selected tab once |
| `scroll DY` | scroll the top-most visible scroll view by DY points |
| `tap ROW` | select row ROW of the visible table (section 0) |
| `play` / `pause` / `seek SEC` | the player (video or audio, through `PTPlayer`) |
| `videomode on` / `videomode off` | the Settings switch 映像を再生する (off takes the picture away at once) |
| `fullscreen on` / `fullscreen off` | the movie full screen or back (only while a video plays) |
| `state` | write `shots/state.json`: tab, view-controller stack, audio state, time, duration, buffered, error, the current entry, rows, offset, resident memory |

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

The orchestrator can walk every screen with:

```
ctl.py tab 0 --shot 01-home
ctl.py scroll 600 --shot 02-home-scrolled
ctl.py tab 1 --shot 03-search
ctl.py open search 猫 --shot 04-search-results
ctl.py open watch <videoId> --shot 05-watch
ctl.py state
ctl.py back
ctl.py tab 2 --shot 06-library
ctl.py tab 3 --shot 07-settings
ctl.py open channel <channelId> --shot 08-channel
ctl.py open playlist <playlistId> --shot 09-playlist
```
