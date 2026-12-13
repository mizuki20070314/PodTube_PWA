# PodTube for iPhone 3G — design notes (orchestrator's plan)

Port of [podtube-ios12](https://github.com/mizuki20070314/podtube-ios12) to the **iPhone 3G**.
This file is the shared source of truth for everyone working on the port. Read it first.

## Target device (measured on the real device, 2026-12-11)

| | |
|---|---|
| Model | iPhone1,2 (iPhone 3G), N82AP |
| iOS | 4.2.1 (8C148) — the last iOS for this device |
| CPU | ARM1176JZF-S, **armv6**, 412 MHz, no NEON, VFPv2 |
| RAM | 128 MB (an app gets maybe 30–40 MB before memory warnings) |
| Screen | 320×480, non-Retina (scale 1.0) |
| Video HW decoder | **H.264 Baseline only** (≤640×480, ≤1.5 Mbps), AAC-LC / HE-AAC |
| Jailbreak | not yet (planned: redsn0w + Cydia + AppSync + OpenSSH) |

## Decisions (agreed with the user)

1. **Backend = the PodTube PWA server** (`api.cgi`), not YouTube directly.
   Default base URL `https://my-dev.sakura.ne.jp/podtube/api.cgi/`. Requests carry the access key in the
   `X-PT-Key` header. The key is entered by the user in Settings (never hard-coded, never committed).
   Server source (read-only reference): `srv/podtube/` in this repository (`api.py` routes,
   `hls.py` media relay, `parsers.py` JSON shapes). The M17 Lua client in `m17/` (same repository)
   is another thin client of the same API — use it as a worked example of the API contract.
2. **TLS is mandatory and lives in the app.** The server only accepts TLS 1.2/1.3 (measured: TLS 1.0/1.1 rejected;
   `ECDHE-RSA-AES128-GCM-SHA256` and `ECDHE-RSA-AES256-GCM-SHA384` accepted; cert `*.sakura.ne.jp` issued by
   "Gehirn RSA Domain Validation Secure Server CA 2"). iOS 4.2.1 only speaks TLS 1.0, so the system networking
   (NSURLConnection, MPMoviePlayer's own HTTP) **cannot** reach it. We vendor **BearSSL** (TLS 1.2 client, C, small,
   no malloc) with our own trust-anchor list, over plain BSD sockets.
3. **Language: Objective-C with manual retain/release (MRC), plus C.** No Swift (needs iOS 7), no ARC
   (needs libarclite which we do not have on Linux). Blocks and GCD are OK (iOS 4.0+), but remember `Block_copy`
   / `[block copy]` under MRC.
4. **Build: GitHub Actions only** (Linux runner): clang 18 + cctools-port `ld64-957.1` + **`iPhoneOS4.3.sdk`**
   (the 5.0/5.1 SDK mirrors have armv7-only UIKit/MediaPlayer/QuartzCore — verified, unusable),
   `-arch armv6 -miphoneos-version-min=4.2`, linked directly with ld64 + `crt1.3.1.o` (→ `LC_UNIXTHREAD`),
   fake-signed with `ldid -S` (SHA-1 only), packaged as an `.ipa`. **Green as of 2026-12-11.**
   Lives in github.com/mizuki20070314/PodTube_PWA, branch `iphone3g`, directory `iphone3g/`, workflow
   `.github/workflows/iphone3g.yml`; see `iphone3g/docs/BUILD.md` there. Headers are 4.3 — APIs added in 4.3
   (e.g. some AVFoundation/MediaPlayer additions) must not be used without a runtime check.
5. **Install: jailbreak (redsn0w) + Cydia packages OpenSSH, afc2d, uikittools — no AppSync** (none exists
   for iOS 4.2.1 any more). The app is installed like a Cydia app: copy `PodTube3G.app` to
   `/Applications/` over AFC2, then run `uicache` as user `mobile` over SSH tunnelled through usbmux (port 22).
   The binary is ldid pseudo-signed (SHA-1). Logs via `com.apple.syslog_relay`. Because it lives in
   `/Applications`, the app's data goes to `/var/mobile/Library/…` style paths — use
   `NSSearchPathForDirectoriesInDomains` and a subfolder named after the bundle id; never assume a sandbox.
6. **Playback, phase 1 = audio.** YouTube no longer serves anything the 3G can decode in hardware: every H.264
   rendition (HLS and DASH) is Main/High profile, and the only Baseline format (itag 18) answers 403. AAC audio
   works. Phase 1 plays the **audio-only HLS rendition of the server's relay** through `MPMoviePlayerController`,
   fed by a **local HTTP proxy on 127.0.0.1** inside the app (the proxy speaks TLS 1.2 to the server).
   Phase 2 (2026-12-12): the **server transcodes** the video to H.264 Baseline (`srv/podtube/bl.py`), and the 3G's hardware decoder plays it. The software-decode spike below is no longer planned, since no YouTube format is decodable by the 3G (see Playback). Former plan: software H.264 decode (FFmpeg's h264 decoder built for armv6) of the 144p/240p
   rendition, drawn with OpenGL ES 1.1, synced to the audio clock.

## API / SDK limits on iOS 4.2.1 (don't use these)

- `NSJSONSerialization` (iOS 5) → use our own JSON parser (`Core/PTJSON`).
- ObjC subscripting `a[i]`, `d[@"k"]` (needs iOS 6 runtime / arclite) → use `objectAtIndex:` / `objectForKey:`.
  Prefer no object literals at all (`@{}`, `@[]`, `@()`), to be safe.
- `__weak`, ARC, storyboards, Auto Layout, `UIAppearance`, `NSURLSession`, `UICollectionView` (iOS 6),
  `UIRefreshControl` (iOS 6), `dispatch_get_main_queue` is fine, `UIActivityViewController` (iOS 6),
  `UIImage imageWithData:scale:` (iOS 6), `NSRegularExpression` (iOS 4.0 — OK), `UIViewController`
  containment (iOS 5) → don't.
- `NSURLConnection` / `MPMoviePlayerController` must only ever be pointed at `http://127.0.0.1:<port>/…`
  (our proxy) or at plain-HTTP hosts — never at TLS-1.2-only hosts.
- Memory: avoid holding whole API responses + parsed trees longer than needed; thumbnails 320×180 JPEG max,
  LRU-cached (≈ 4 MB), respond to memory warnings.

## Repository layout (planned)

```
App/            Objective-C app (UIKit, MRC)
  Core/         PTTLS (BearSSL socket wrapper, C), PTHTTP (HTTP/1.1 client, keep-alive, chunked, gzip via libz),
                PTJSON (parser → NSDictionary/NSArray), PTAPI (PWA server client), PTProxy (local HTTP media proxy)
  UI/           view controllers
  Resources/    Info.plist, icons
ThirdParty/bearssl/   vendored BearSSL (MIT)
tools/dev.py    device tool (Windows, Python stdlib only): info / apps / push / install / syslog / crashes
.github/workflows/build.yml
docs/
```

## Device facts for tools

- usbmuxd: Apple Mobile Device Service on `127.0.0.1:27015` (Windows). Pair record:
  `C:\ProgramData\Apple\Lockdown\<udid>.plist`.
- lockdownd on iOS 4 needs session TLS **1.0** with `AES128-SHA`, `OP_LEGACY_SERVER_CONNECT`
  (Python: `ctx.maximum_version = TLSv1`, `set_ciphers("AES128-SHA:AES256-SHA:DES-CBC3-SHA:@SECLEVEL=0")`).
  A modern ClientHello just times out. Working probe: see `tools/` once written.

## tools/dev.py

Windows device tool, Python 3.13, **stdlib only**. Run from the repo root: `python -I tools\dev.py <command>`.
Add `--udid <UDID>` when more than one device is attached.

It talks to usbmuxd (Apple Mobile Device Service, `127.0.0.1:27015`), takes the attached device from that list,
and loads its pair record from `%ProgramData%\Apple\Lockdown\<udid>.plist`. Lockdown and any service that asks for
`EnableServiceSSL` use the TLS 1.0 legacy context described above. The host cert/key are written to a temp dir only
while OpenSSL loads them, and the dir is deleted right after. Nothing is written into the repo.

| Command | What it does |
|---|---|
| `info` | name, ProductType, HardwareModel, ProductVersion, BuildVersion, UDID, CPU arch, free data disk; whether `com.apple.afc2` starts (jailbreak FS); whether `com.saurik.Cydia` is installed |
| `apps [--all]` | installation_proxy Browse. User apps by default; `--all` adds System apps |
| `ls [--afc2] PATH` | list a directory (type and size), or show one file |
| `push [--afc2] LOCAL REMOTE` | upload in 64 KB chunks; checks the size on the device afterwards |
| `pull [--afc2] REMOTE LOCAL` | download; checks the size; writes `LOCAL.part` and renames it on success |
| `rm [--afc2] REMOTE` | delete a file or an empty directory (refuses `/`) |
| `install FILE.ipa` | checks the zip has one `Payload/*.app/Info.plist`; uploads to `/PublicStaging/<name>.ipa`; runs installation_proxy `Install` (`PackageType: Developer`) and prints progress; afterwards removes the staged copy, and `/PublicStaging` too if this run created it |
| `uninstall BUNDLE_ID` | installation_proxy `Uninstall`, printing progress |
| `syslog [--grep REGEX] [--seconds N]` | streams `com.apple.syslog_relay` (NUL-separated messages, decoded as UTF-8). The relay replays recent history first. Stops after N seconds or on Ctrl+C |
| `crashes [--pull DIR] [--grep REGEX]` | runs `com.apple.crashreportmover` (waits for its `ping`), then lists or pulls files from `com.apple.crashreportcopymobile`. The mover moves new reports into the copy-able area, as `idevicecrashreport` does |
| `tunnel [--local-port 2222] [--remote-port 22]` | usbmux TCP forwarder, like iproxy: listens on `127.0.0.1:<local>` and opens one usbmux connection per client to the device port; both directions run in threads. Ctrl+C stops it. Warns if nothing listens on the device port yet |
| `ssh-setup` | needs AFC2. Creates `%USERPROFILE%\.ssh\podtube3g_ed25519` and `podtube3g_rsa` (RSA 2048) once, with no passphrase. Appends both public keys to `/var/root/.ssh/authorized_keys` and `/var/mobile/.ssh/authorized_keys` (creates the folders; a key already present is not added again). Prints the ssh command lines |
| `sh [command ...]` | runs a command as root over SSH, through an in-process tunnel on a free local port. The words are joined with spaces, as with ssh, so quote the whole command for the phone's shell (`sh "ls -l /var/mobile"`). No command = interactive shell. Exit code = the remote exit code |
| `deploy FILE.ipa\|App.app` | needs AFC2 and SSH. Uploads the bundle to `/Applications/<Name>.app.new` over AFC2 (each file's size is checked). Then, over SSH (`sh -s`): `killall` the executable (errors ignored), move the old bundle aside, move `.new` into place, `chown -R root:wheel`, `chmod -R a+rX`, `chmod 755` the executable, delete the old copy, and run `su mobile -c uicache` (fallback `uicache`). Prints timings. If the move into place fails, the old bundle is put back |
| `launch BUNDLE_ID` | over SSH: runs `open <bundle-id>` if the phone has `open` (Cydia `com.conradkramer.open`); otherwise it tells you to tap the icon |
| `dataput BUNDLE_ID LOCAL REMOTE_REL` | needs AFC2. Copies a local file to `/var/mobile/Library/<bundle-id>/<REMOTE_REL>` (folders are created). Prints the destination and byte count, never the content |
| `dataget BUNDLE_ID REMOTE_REL LOCAL` | needs AFC2. The reverse of `dataput` (LOCAL may be a folder) |

`--afc2` is `com.apple.afc2` (whole filesystem). Without a jailbreak it fails with `InvalidService`, and the tool says so.
Plain `com.apple.afc` is rooted at the media partition (`/var/mobile/Media`).

Device notes (iOS 4.2.1):
- AFC `FILE_OPEN` replies with opcode 14 (`FILE_OPEN_RES`, carrying the 8-byte handle), not `DATA`.
- An unsigned dummy IPA fails in installation_proxy at the inspection step (`PackageInspectionFailed`, 20%), so it does not exercise the signature/AppSync path.

### SSH, deploy and data (jailbroken phone only)

- Everything here needs the jailbreak (redsn0w + Cydia: OpenSSH, afc2d). `ssh-setup`, `deploy`, `dataput` and
  `dataget` need `com.apple.afc2`; `sh`, `deploy` and `launch` need sshd on device port 22. Without them the tool
  stops with a message that says what is missing, before it changes anything on the phone.
- Login goes through the in-process `Tunnel` (the same forwarder as `tunnel`), so no port needs forwarding by hand.
  ssh runs as `root@127.0.0.1` with `-o StrictHostKeyChecking=accept-new -o HostKeyAlias=podtube3g
  -o UserKnownHostsFile="<.ssh>/podtube3g_known_hosts" -o BatchMode=yes`. `HostKeyAlias` keeps a single known_hosts
  entry even though the local tunnel port changes; `BatchMode` stops ssh from waiting for a password.
- Key choice: the first login of each run tries `podtube3g_ed25519`, then `podtube3g_rsa` with the options in
  `LEGACY_SSH_OPTS` (`PubkeyAcceptedAlgorithms`, `HostKeyAlgorithms`, `KexAlgorithms`, `Ciphers`). OpenSSH older than
  6.5 does not know ed25519, so expect the RSA fallback on an old phone. Add options to `LEGACY_SSH_OPTS` if a
  handshake still fails.
- Keys are kept only in the user's `.ssh` folder, never in the repo. `PODTUBE_SSH_DIR` moves that folder, for tests
  only. The tool never stores the server access key: `dataput` copies a file you choose, so keep that file outside
  the repo.
- `deploy` moves the old bundle aside rather than deleting it first, so a failed move puts the old version back.
  Its `killall` and `chmod` use `CFBundleExecutable` from the bundle's `Info.plist`.

## Core networking (C)

Portable C99 in `App/Core/` (no Objective-C). TLS is BearSSL 0.6 vendored in `ThirdParty/bearssl/`
(`VERSION.txt` has the tarball SHA-256; compile every `src/**/*.c` with `-I inc -I src`, and `-w`
if you want quiet logs; autodetection picks the 32-bit code on armv6). Build and test on Windows:
`powershell -ExecutionPolicy Bypass -File tests\host\build.ps1` (add `-Variant 32` for the ILP32 code
path the 3G runs). Output goes to `tests\host\out\` (git-ignored). Exit code = number of failures.

Files and roles:
- `pt_sock.h/.c`: the only `#ifdef _WIN32` for sockets. BSD sockets everywhere else; `SO_NOSIGPIPE` on Darwin.
- `pt_tls.h/.c`: blocking TLS 1.2 (BearSSL `br_sslio`) or plain TCP behind one API. Resumes sessions per host:port.
- `pt_http.h/.c`: HTTP/1.1 client. Keep-alive pool, chunked, gzip (`PT_HAVE_ZLIB`), redirects, streaming.
- `pt_json.h/.c`: JSON parser to a read-only tree in one arena.
- `pt_trust_anchors.h` and `pt_trust_anchors.c` (generated): 18 roots. Regenerate with
  `python -I tools/gen_trust_anchors.py` (`--check` for CI). Sources and fingerprints: `tools/roots/SOURCE.txt`.

Main API (C99; error codes are the `PT_*_E_*` enums in each header, `*_strerror()` for text):
```c
pt_http_client *pt_http_client_new(void);           void pt_http_client_free(pt_http_client *);
int  pt_http_send(pt_http_client *c, const pt_http_request *req, pt_http_response *resp);
void pt_http_response_free(pt_http_response *);     void pt_http_close_idle(pt_http_client *);
void pt_http_get_stats(const pt_http_client *, pt_http_stats *);   /* requests, connects, handshakes, resumed, reused */
const char *pt_http_strerror(int err);

pt_tls_conn *pt_tls_connect(const char *host, unsigned port, int use_tls, int timeout_ms,
                            pt_tls_sessions *sessions, int *err);
int  pt_tls_write_all(pt_tls_conn *c, const void *buf, size_t len);   /* 0 or -1 */
int  pt_tls_read(pt_tls_conn *c, void *buf, size_t len);             /* >0 bytes, 0 closed, -1 error */
void pt_tls_close(pt_tls_conn *c);
pt_tls_sessions *pt_tls_sessions_new(void);         void pt_tls_sessions_free(pt_tls_sessions *);

pt_json_doc *pt_json_parse(const void *data, size_t len, pt_json_error *err);   /* err: code, offset */
void pt_json_free(pt_json_doc *);                   const pt_json *pt_json_root(const pt_json_doc *);
const pt_json *pt_json_get(const pt_json *obj, const char *key);    /* first match, NULL if absent */
const pt_json *pt_json_at(const pt_json *arr, size_t i);            size_t pt_json_count(const pt_json *);
const pt_json_member *pt_json_member_at(const pt_json *obj, size_t i);  /* key, key_len, value */
int pt_json_get_string(const pt_json *v, const char **s, size_t *len);  int pt_json_get_number(const pt_json *v, double *d);
int pt_json_get_int(const pt_json *v, int64_t *i);                       int pt_json_get_bool(const pt_json *v, int *b);
```
`pt_http_request`: `method` (NULL = GET), `url` (http:// or https://), `headers`/`nheaders`, `body`/`body_len`,
`timeout_ms` (0 = 20 s), `max_redirects` (0 = return 3xx; up to 3 followed), `max_body` (0 = 4 MB), and for
streaming set `on_data(ctx, bytes, len)` (non-zero aborts) and optionally `on_headers(ctx, head)`.
`pt_http_response`: `head` (`status`, `content_length`, `chunked`, `gzip`, `content_type`, `location`,
`headers`, `final_url`), `body` (buffered mode, NUL-terminated), `body_len`.
Client headers `Host`, `Content-Length`, `Transfer-Encoding`, `Connection` are rejected. CR/LF in values is rejected.

Behaviour the Objective-C layer must know:
- Errors to show: `PT_HTTP_E_CLOCK` = "device clock is wrong" (certificate date check); `UNTRUSTED`, `NAME`,
  `CERT`, `TLS` = certificate or handshake problems; `TIMEOUT`, `CONNECT`, `RESOLVE`, `IO`, `TRUNCATED` = network.
- One `pt_http_client` per thread (not synchronised). The API client and the media proxy each get their own.
- Keep-alive: idle connections live 15 s, up to 4 per client. A pooled connection that dies before any response
  byte is retried once on a new connection, for any method, so a POST can in rare cases run twice.
- The sakura server (`my-dev.sakura.ne.jp`) chains to **Sectigo Public Server Authentication Root R46**
  (intermediate "Gehirn RSA Domain Validation Secure Server CA 2", which the server sends).
- Limits: 4 MB buffered body (decoded), 64 KB response head, 256 headers, JSON depth 128, 500 000 values,
  numbers up to 400 characters, strict UTF-8 in strings. A TLS connection costs about 33 KB of I/O buffer plus its context.
- iOS build notes: compile `App/Core/*.c` with `-std=c99 -I ThirdParty/bearssl/inc -I App/Core`. Add
  `-DPT_HAVE_ZLIB` and link `-lz` (it is in the iOS SDK) to enable gzip. Do not define `BR_64` for armv6.
- Not implemented: IPv6 literal URLs, `Expect: 100-continue`, chunked request bodies, HTTP proxies, client
  certificates, TLS 1.3 (the server does not need it).
- Verified on the PC: the 64-bit and forced 32-bit (`-Variant 32`) builds both pass; the BSD socket branch
  and the ILP32 build compile with `-Werror` against stub headers. Gzip has only been compile-checked
  (this PC has no zlib). Run the host test on the device once it is up.

## Services (ObjC)

The service layer lives in `App/Services/` (Objective-C, MRC, iOS 4.2 APIs only) on top of the C core. C
helpers for playlists live in `App/Core/pt_hls.c` (host-tested). Public headers are the contract for the UI
author; nothing in the UI calls the C core directly.

| Header | Role |
|---|---|
| `PTErrors.h` | `PTErrorDomain`; codes `PTErrorNetwork`, `PTErrorClock` (device clock wrong), `PTErrorTLS`, `PTErrorProtocol`, `PTErrorKey` (401/403, `locked`), `PTErrorBotcheck` (429), `PTErrorServer` (the server's `{"error":{...}}`, code in `PTServerCodeKey`), `PTErrorNotFound` (404/410), `PTErrorCancelled`, `PTErrorInternal`, `PTErrorPlayback` |
| `PTJSON.h` | `+objectWithData:error:` (pt_json tree to Foundation), `+dataWithObject:` (encoder: escapes, `\uXXXX` for non-ASCII); `pt_string:`, `pt_dict:`, `pt_array:`, `pt_int:`, `pt_double:`, `pt_bool:` on NSDictionary and `pt_dictAt:`, `pt_stringAt:` on NSArray (nil / 0 on a type mismatch) |
| `PTNet.h` | `+[PTNet shared]`, `-runOnLane:task:done:` returns a `PTNetToken` (`cancel`). A `PTNetTask` runs on the lane thread with a `PTNetSession` (`fetchMethod:url:headers:body:timeout:maxBytes:`, `isCancelled`); `PTNetDone` runs on the main thread, never after a cancel. `PTNetResponse`: status, headers (lower-case), body, error, elapsed |
| `PTSettings.h` | `serverURL` (https, trailing `/`), `accessKey`, `language` (ja), `region` (JP), `visitorId`, `maxHeight`; `selfTestOnLaunch`; `reload`; `summary` (never the key) |
| `PTModels.h` | `PTVideo` (videoId, title, channelName, channelId, channelAvatar, thumbnail, duration, views, published, isLive, isUpcoming, isShort), `PTChannelRef`, `PTPlaylistRef`, `PTFeedItem`, `PTFeed` (items, sections, continuation, endpoint; `allVideos`) |
| `PTAPI.h` | `+[PTAPI shared]`: `initializeWithDone:`, `homeSeen:fresh:`, `continuation:endpoint:`, `searchQuery:filters:`, `suggestionsFor:`, `watchVideo:playlist:`, `commentsToken:`, `repliesToken:first:`, `channelId:`, `channelTab:params:`, `playlistId:`, `playVideoId:`. Each returns a `PTNetToken`; done on the main thread. `PTURLEncodeComponent()` |
| `PTImageCache.h` | `imageForURL:size:done:` (token; cache hits call done before returning), `cachedImageForURL:size:`, `purgeMemory`, `clearDisk` |
| `PTAudioPlayer.h` | `+shared`, `playVideoId:`, `play`, `pause`, `togglePlayPause`, `stop`, `seekToTime:`; `state` (`PTAudioState`), `currentTime`, `duration`, `bufferedTime`, `title`, `error`. Notifications `PTAudioPlayerStateChangedNotification`, `PTAudioPlayerTimeNotification` (2 Hz), `PTAudioPlayerDidFinishNotification` |
| `PTSelfTest.h` | `+shared`, `start`, `running`, `delegate` (not retained). Steps: init, home, search (猫), watch, audio |

Threads and memory budget:
- Main thread: all public calls, the state machine of the audio player, the AudioQueue callbacks (they are
  delivered on the main run loop), and every done block.
- Three PTNet lanes, one thread each, one `pt_http_client` each (the C client is not thread-safe): API (JSON;
  the parse runs on the lane), image (disk read, fetch, decode), media (playlists and segments). One job at a
  time per lane, in order.
- Budget (128 MB device, about 30–40 MB per app): TLS and I/O per lane about 0.3 MB at most; a home feed JSON
  of about 1 MB peaks near 3–5 MB while its tree is built, then it is freed; decoded thumbnails LRU 3 MB
  (120×68 is 33 KB each); thumbnails on disk capped at 20 MB (`Library/Caches/com.podtube.iphone3g/img`);
  audio: 3 AudioQueue buffers of 16 KB, at most 3 segments ahead of the parser (each about 80–120 KB), an 8 KB
  parse chunk, and downloads kept about 25 s ahead of the play position.

Decisions taken while building it (checked against the live server, 2026-12-11):
- Audio rendition: the master is requested with `maxh=360`, not 144. At 144 only the HE-AAC group
  (`mp4a.40.5`, group 233) is offered for that video; at 360 the AAC-LC group (`mp4a.40.2`, group 234) is
  listed too, and `pt_hls_pick_audio` prefers it (falls back to any group). The LC segments were checked in
  the host test: ID3v2 of 73 bytes, then ADTS profile LC at 44.1 kHz, the frame chain ends exactly at the end.
- Open issue, relay side: in 2 of about 30 live sessions (two segments each, host test) segment 1 of the
  AAC-LC rendition answered 404. The second time all three attempts failed. A repeat of the same request
  sequence (12 fresh sessions, 5 test runs) did not reproduce it, and the cause is not known: the relay's
  answer is now logged. Recovery in the app: after a 404 the media playlist is read again (the relay
  rewrites its copy on that request), then the segment is asked for again, twice at most
  (`PTAudioPlayer`, `PTErrorNotFound`). The host test does the same and prints the relay's answer.
- Images: `i.ytimg.com` is fetched directly over TLS (`mqdefault.jpg`, `hqdefault.jpg` above 320 px, never
  WebP); other hosts go through the keyless relay `api.cgi/img?u=`.
- Position: the wall clock while playing plus the start offset, not the decoder's sample count. The HE-AAC
  group's ADTS headers say 22.05 kHz (the core rate, the output is 44.1 kHz with SBR), so a clock derived from
  the stream's sample rate would run at half speed for that rendition.
- Provisioning: `/var/mobile/Library/com.podtube.iphone3g/config.plist` (`server`, `key`, `selftest`) overrides
  NSUserDefaults for the server and the key. It is written with `dev.py dataput`.
- The host test takes the access key from a file named by `PODTUBE_API_KEY_FILE` (or `build.ps1 -ApiKeyFile`).
  It reads the file itself and never prints it. Without it the live checks are SKIP.

Risks on iOS 4.2.1 / armv6 (not testable on the PC; the device self-test is the test):
- AudioFileStream with ADTS across segment boundaries: each segment's ID3 is stripped, but the frames of one
  track are fed to one stream. If the stream rejects a boundary, playback fails with "decoder error" (see
  `PTAUDIO` lines).
- AudioQueue with implicit HE-AAC in ADTS (not used by default, but the fallback can pick it).
- `objc_setProperty` is imported (copy and retain setters). It is in the 4.3 SDK's libobjc; it must be in the 4.2.1 runtime too.
- Background audio needs `UIBackgroundModes = audio` (set) and the MediaPlayback session (set). On the device (2026-12-12)
  it does not hold: the app is suspended in the background even with the audio playing. See the last section.
- No MPNowPlayingInfoCenter (iOS 5). Remote-control events are for the UI to wire (`togglePlayPause`).
- Blocks use the libSystem runtime (no libdispatch calls are made by these services).

Verification so far:
- Host test (`tests/host/build.ps1`, live key): 58 passed, 0 failed, 0 skipped, for both `-Variant 64` and `-Variant 32`.
  The HLS checks: play (HLS available), master (group 234, AAC-LC), media (38 segments, 213 s, no MAP, no key), two segments (ID3 73 bytes, ADTS to the end).
- The Objective-C layer has not run on a device yet. Device run: `python -I tools\dev.py syslog --grep PTSELFTEST`
  after installing and provisioning `config.plist`.

## Playback: the video picture (phase 2, started 2026-12-12)

**Current route (since 2026-12-12, the default path).** The 3G's decoder takes H.264 Baseline only. Measured on 4
videos: YouTube's itag 18 is Main 3.0 too, and HLS and DASH are Main/High; the device logs
`H264Decoder ERROR: This profile: 77, is not supported` (mediaserverd). So the server transcodes:
`play` answers `"baseline": true` for an HLS video that is not live, and the first playlist request of the session
starts `srv/podtube/bl.py` (one fetch process copies the <=360p H.264 and the AAC-LC audio from googlevideo into a pipe;
one encoder makes Baseline 480x270, 500 kbps, 6 s MPEG-TS segments, an event playlist with relative names). The movie
reads `http://<host>/podtube/api.cgi/hls/<sid>/bl/index.m3u8` (`MPMoviePlayerController`, streaming source). Plain HTTP,
because the 3G's movie player cannot speak TLS 1.2; the session id is the only credential the media routes take. Settings
`mediaOverHTTP` (default YES) NO sends it through `pt_proxy` instead: `/h/<token>/index.m3u8` (the proxy fetches the base
over TLS, and the playlist's relative names resolve to `/h/<token>/<n>.ts`). The session comes from the play answer the
audio already has (`PTAudioPlayer -playInfo`), so a video is resolved once. Limits and fallbacks: bl.py (two transcodes
at a time, 503 for a third; 90 s without a request stops a transcode; 300 MB cap; 410 after a stop, which falls back to
audio). The itag-18 / WEB_EMBEDDED resolve below is no longer on the default path; its code stays (`PTVideoResolver`,
`ejs/*`, `pt_yt`).

**Measured (2026-12-12).** Server: a 3:33 video transcodes in about 5 s (CPU 14 s user for 213 s of video in the first
pipeline; the fetch and the encoder together use about 2 cores while they run); a 45-minute video in about 2 minutes
(228 s user CPU, 450 segments, playlist 2700 s). The two-transcode limit answers 503 `busy` to a third request
(production, 3 sessions at once). The encoder is about 133 MB of address space, the fetch about 82 MB. Two transcodes
were SIGKILLed (exit 137) within 1-7 s in that test, with no kill record reachable from this account; the playlist then
answers 410 and the phone falls back to audio (the exit code is logged now: `podtube.log`, "bl failed ... exit 137").
Device (iPhone 3G, iOS 4.2.1): the stream plays in hardware (no profile-77 error), the first frame 4-6 s after the
start; leaving the page hands the video back to audio at its position; opening it again resumes the video from the
audio position; no crash reports. The movie's `naturalSize` is 853x480 for this stream (a master playlist with
RESOLUTION=480x270 did not change it; the encoded picture is 480x270, SAR 1:1, drawn aspect-fit).

What the earlier route built (see the files in `App/Core/pt_yt.*`, `pt_proxy.*`, `pt_thread.*`, `App/Services/PTPlayer`, `PTVideoPlayer`, `PTVideoResolver`, `PTVideoProxy`):

- **Resolve** (`PTVideoResolver`, on PTNet lane `PTNetLaneVideo`), since 2026-12-12 the **WEB_EMBEDDED_PLAYER**
  client (the embedded web player; yt-dlp's `web_embedded`), in four steps:
  1. server `GET ejs/player?v=<id>`: the embed page's `INNERTUBE_CONTEXT` (its `thirdParty.embedUrl` set to
     `https://www.reddit.com/`, as yt-dlp does), `encryptedHostFlags` of the embedded player, the visitor, the
     player path and `signatureTimestamp` (8-digit form, e.g. 20795001);
  2. phone: `pt_yt_web_player` posts `/youtubei/v1/player` with that context and the playbackContext, so the
     URL is bound to the phone's address; itag 18 comes back with `url` (or `signatureCipher`);
  3. server `POST ejs/solve` (only when the URL has challenges): `n` (and `s`, as `sp=`) answered by the bundled
     solver, see below;
  4. phone: `pt_sig_finish` builds the URL, and `pt_yt_stream_ready` waits for the first `bytes=0-1023` to
     answer 206 (2 s warm-up, then once a second, 12 s at most). Then the proxy serves it.
  ANDROID_VR is no longer resolved (its itag 18 stops at about 60 s). `VWMOAdnXKsw` and `2exWEKrUjro` are
  verified live from this PC and by `tests/host` (87 checks, both variants).
- **Relay** (`pt_proxy`): a listener on 127.0.0.1 (ephemeral port). `GET/HEAD /v/<32 hex>.mp4` fetches the
  registered googlevideo URL over TLS with pt_http, forwards the client's single byte Range, and relays
  the upstream status and Content-Range. Streams in chunks of at most 64 KB. The player closing the
  socket aborts the upstream transfer. Upstream 403/404 are relayed as is; a failed connection gives 502
  (504 on timeout). At most 8 connections; more get 503. One thread and one pt_http_client per connection.
- **Movie**: `MPMoviePlayerController` on `http://127.0.0.1:<port>/v/<token>.mp4`, with
  `controlStyle = None` (the watch page has its own transport), `useApplicationAudioSession = YES`,
  `movieSourceType = File`. Only iOS 2.0 to 3.2 members are used (checked against the 4.3 SDK header:
  (checked against the 4.3 SDK header). Not used, because they are iOS 4.0 to 6.0 members that the 4.2.1
  runtime may lack: `readyForDisplay` (6.0), `allowsAirPlay`, `accessLog`, `errorLog` (4.3), `timedMetadata` (4.0).
- **PTPlayer** (the facade every screen uses): one state machine over two backends. Video is wanted only
  for the video the watch page on screen shows, with the Settings switch on, in the foreground. Otherwise
  it is audio (PTAudioPlayer, the HLS relay). Only one backend runs at a time. States are PTAudioState
  values for both. Rules:
  - the video falls back to audio at the same position when: the resolve fails, the stream has no
    itag 18 or no contentLength, the movie reports an error (before or after its first frame), no first
    frame in 40 s, the proxy answered 4xx/5xx after the movie started, or the movie stalls for 20 s;
  - the watch page leaving the screen moves the video to audio (the mini player shows it);
  - going to the background moves the video to audio and starts a background task so that the audio can
    start (UIBackgroundModes audio; on the device the app is suspended in the background: see the last section). Coming back to the foreground
    returns to video if the video was playing and its page is on screen;
  - a switch from audio to video keeps the audio's pause state.
- Settings: `映像を再生する` (default ON, NSUserDefaults `PTVideoEnabled`). Debug: `videomode on|off`,
  `fullscreen on|off`, and `state.json` has a `video` section (mode, movie states, proxy counters, the last
  fallback reason).

**The solver is on the server** (`srv/podtube/ejs.py`, `ejs/ytsolver.js` = the iOS app's bundle, yt-dlp-ejs 0.9.0,
with its header; `ejs/run.js` wraps it). node runs with `--jitless`: measured on the Sakura host, the default
V8 reserves about 650 MB of virtual memory, and node processes that size were killed within a fraction of a
second, while `--jitless` runs at about 124 MB VSZ and 45 MB RSS. A first solve for a new player (base.js read
and solved, preprocessed copy kept) takes about 4 s and peaks at about 200 MB; later solves of that player take
about 0.2 s and 85 MB. Answers are cached per player (`~/.podtube/cache/ejs`, the two newest players kept).

**Resolved (2026-12-12): full-length video.** The ANDROID_VR URL is served by range for about the first minute
only (below). The WEB_EMBEDDED_PLAYER URL is served in full (206 at the start, the middle and the end of
240 MB and 14 MB files, with yt-dlp 2026.12.06 and with this code). What it needs, measured:
- the embed page fetched with `Referer: https://www.reddit.com/` and `Accept-Language: en-us,en;q=0.5` (the
  `encryptedHostFlags` and the embedded player context are issued for that origin: without the Referer the
  player answers ERROR, "This video cannot be played");
- the player build the page names (`en_US` vs `ja_JP` pages name different builds, and their `n` code differs:
  a solve with the wrong build gets 403 on every URL);
- the `n` answer from the bundled solver (`ytsolver.js`, ejs 0.9.0): equal to yt-dlp's answer for the same
  challenge;
- a **first range no sooner than about 2 s after the player response**: a `bytes=0-65535` asked within about a
  second of it failed with 403 in about half the cases (0 s: 3 of 6 ok; 1 s: 5 of 6; 2 s and later: every one
  of 20 ok). The URL works afterwards for all its ranges. Hence `pt_yt_stream_ready`.
- Not needed (tested, no effect): cookies on the media request or on the player request, IPv6, the
  `acceptHeader` / `timeZone` fields, the UA suffix, the remote address in the context (the server-fetched
  context works the same once `remoteHost` is the requester's; the server still reports its own address there).
- Unexplained: a 403 rate of about 40% on fresh URLs during the tests, against yt-dlp's 0 in about 20 URLs. The
  2 s warm-up removes the cases seen; the test runs are the evidence, not a rate model. Watch it on the device.

The ANDROID_VR facts that led here (kept for reference): googlevideo served the itag 18 URL by range only for
about the first minute of the media.
**Earlier measured limit (2026-12-12):** googlevideo serves the itag 18
URL by range only for about the first minute of the media. Measured on two videos with curl and the host
test: sequential 64 KB ranges are answered 206 up to about 5.3 MB of a 240 MB file (`VWMOAdnXKsw`, 2700 s;
about 60 s) and up to about 1.46 MB of a 13.9 MB file (`2exWEKrUjro`, 587 s; about 62 s), then 403 for every
later range, for the rest of the window. Open-ended ranges (`bytes=N-`) get 403 even at 1 MB. A 20 s pause, a
different User-Agent (ANDROID_VR's), a `cpn` parameter, a Referer/Origin, HTTP/1.1, and a `range` query
parameter do not change it. The ANDROID client (3) returned 400 for the same request, so it was not usable
in the test. So: the proxy works and relays the 403 truthfully; the phone can show the first minute of
any video through this route, and then the fallback takes over with the audio. Full-length video needs
another source of the picture (another client identity that serves ranges beyond the window, or a
different format). Decided 2026-12-12: the WEB_EMBEDDED_PLAYER client (above).

Unverified until the device runs it: that MPMoviePlayerController reads `http://127.0.0.1` through the
proxy on iOS 4.2.1 (its requests, Range use, and what it does with a 403 mid-play), the background switch,
the fullscreen transition, and the fallback timings.

## UI (App/UI, App/Library, App/Debug)

Full description: `docs/UI.md` (screens, navigation, storage, memory rules, the debug control and its commands).

| Piece | Files | Role |
|---|---|---|
| Tabs | `UI/PTRootController` | `UITabBarController`: ホーム, 検索, ライブラリ, 設定; mini player host; remote control first responder |
| Lists | `UI/PTFeedController`, `PTListRow`, `PTRowCell`/`PTRowView`, `PTPullHeader` | one table; manual pull-to-refresh; infinite scroll; images for visible rows only; at most 200 rows |
| Screens | `UI/PTHomeController`, `PTSearchController`, `PTWatchController`, `PTChannelController`, `PTPlaylistController`, `PTLibraryController`, `PTSettingsController` | the screens of the plan (phase 1, audio) |
| Playback | `UI/PTNowPlaying`, `UI/PTMiniPlayer` | the queue, up next, autoplay, resume, history, remote control; the 44-pt bar |
| Routing | `UI/PTRouter`, `UI/PTLinkParser` | pushes the screens; YouTube links typed in search |
| Look | `UI/PTTheme`, `UI/PTStrings` (ja/en), `UI/PTIcon` + `UI/PTIconData.c` | dark colours; strings; Material icons drawn with CoreGraphics |
| Data | `Library/PTLibrary` | history, watch later, channels as plists in Application Support |
| Test channel | `Debug/PTDebugControl`, `tools/ctl.py` | command files on the device (only with `debug` = true) |

Service-layer additions made for the UI: `PTSettings` read-only `serverProvisioned`, `keyProvisioned`,
`debugControl`; `PTAPI -resolveURL:done:` (the `resolve` route).

Generated files: `UI/PTIconData.c` comes from the original app's `IconData.swift`:
`python -I iphone3g\tools\make_icons.py <IconData.swift>` (52 icons; re-run only when the list changes).

Device control (after the jailbreak): `python -I iphone3g\tools\ctl.py <command> [--shot NAME] [--state]`.
The commands are listed in `docs/UI.md`; screenshots go to `iphone3g/shots/` (git-ignored). The app reads
commands only when `config.plist` has `debug` = true.

Decisions made for the UI (not in the plan above):
- Rows are horizontal (120×68 thumbnail beside the text), not full-width 16:9 as in the original, so that
  the images are small enough for the 3G's budget. Watch artwork is 320×180.
- Pull-to-refresh asks the home feed with `fresh: NO` (the visitor is kept); the watched ids are the "seen" list.
- Lists keep at most 200 rows. The UI language is the same setting as the server language (PTSettings
  `language`): it changes the strings at once; screens already open keep their titles until they reload.
- Watch later and subscriptions are local (there is no sign-in in this phase).

## Device check of 2026-12-12 (evening): what was fixed, and what is not

Builds: iphone3g commits 008e290 .. 18b1d2f. Every one passed CI with 29 of 29 gates. Each was deployed with `dev.py deploy`
and checked with `ctl.py` and the log (`dev.py syslog`).

Fixed, and seen on the device:
- **Channel and playlist pages were empty.** A pushed controller gets no viewWillAppear or viewDidAppear on the 3G: the
  tabs' navigation controllers are not contained, so UIKit does not forward them. The first load of those pages was in
  viewDidAppear, so nothing ever asked. Now the root forwards appearance to the pushed screens of the selected tab
  (UINavigationControllerDelegate, `PTRootController`), and the channel and playlist ask for their first page in
  viewDidLoad. Checked: `PTCHANNEL ...: name 5, tabs 3`; the channel header, the tabs and the video rows show.
  `PTPLAYLIST ...: title 13, first page items 20`; the playlist title, count, すべて再生 and the rows show.
- The **comments** screen (pushed) had the same fault and now loads (1675 comments on the test video).
- The **settings** access-key row shows its state over the field (config.plist, 設定済み or 未設定). The field's own
  placeholder does not show on this theme. The key itself is never shown.
- The **watch page**: the picture and its transport are pinned above the list (the list's top inset is the picture's
  height, `topInset`), and the related list scrolls under it. Checked: the offset is -180 and the cards pass under the
  picture. The mini bar is hidden while a watch page is on screen and shown on other screens while audio is loaded.
  A screen pushed over the watch page takes its video to audio at the same position (checked: "to audio at 116.3 s",
  audio "playing from 116.25 s").
- **Stacks**: opening a watch page while one is in the stack reuses it (checked: Home, Watch after two videos).
  A tap on the selected tab (and `ctl.py tab N` for the current tab) pops it to its root and scrolls to the top (checked).
  The mini bar returns to the watch page that is in a stack, or opens a new one.
- **Autoplay**: the 13 s Short ended at 12.9 of 12.9 s and the next related video started (checked: `PTAUTO next video`,
  `PTVIDEO start`). The row reads 次の動画 at the left and 自動再生 with its toggle at the right. The default is ON; a
  choice saved by an earlier build (the switch had no default) is reset to ON once (`PTAutoplayDefaultOn`).
- **Video position**: a movie clock that reads NaN or negative is replaced by the last usable position, moved on by the
  wall clock while the video plays, and clamped to [0, duration]. The transcoded stream reports a NaN duration (the logs
  say "of nan s"); the positions in the logs are sane. The -192 s case did not come back in these tests.
- **History avatars**: each history entry keeps its channel's avatar URL from now on (older entries have none and show
  none). Checked: the new entry shows its round avatar.
- **Thumbnails**: i.ytimg.com is fetched over plain HTTP (the same bytes answer 200, no redirect; the TLS handshake costs
  the ARM11 about a second). Not timed on the device.
- **Shorts**: the list asks for up to four home pages while it has fewer than 24 Shorts. This account's home feed holds
  only two Shorts, so the list still shows two. A real fix needs more Shorts from the server (`reel/seq` gives about
  eight ids per seed; each needs a `reel/item` call), which means a server batch route. Not done.

NOT fixed: background audio.
- Facts measured on the device (iOS 4.2.1, the app as deployed):
  - `beginBackgroundTaskWithExpirationHandler` is refused while the video or the audio plays (`backgroundTimeRemaining`
    is DBL_MAX). The system pauses a movie with a picture when the app leaves the foreground, and a video cannot play in
    the background (Cocoa with Love, iOS 4.3 measurements; the same here).
  - Audio only (no movie, the AudioQueue playing, `UIBackgroundModes = audio` in the device's Info.plist, checked, and
    `UIApplicationExitsOnSuspend` NO): after `uiopen http://example.com/` the process stops logging within about 2 s and
    does not answer the debug control for 45 s or more. The "PTAUDIO alive" line (every 20 s) stops: the process is
    suspended, not running. Decisive (the last build, a531590): a heartbeat thread in the debug control (it writes the
    time to `com.podtube.iphone3g/heartbeat.txt` every 5 s, from its own thread, so the run loop does not matter) stopped
    about 4 s after the audio (state 3, Playing, alive at 19:52:00) was left in the background at 19:52:05, and the
    file did not change for the 60 s that followed. So the whole process is suspended: the audio background mode does not
    keep this app alive on the device, even with audio playing, unmuted, in an active MediaPlayback session.
  - The same happens with nothing else in the app: a build with `silence.flag` in the data folder starts a silent
    AudioQueue at launch (16-bit stereo PCM, zeros; no network, no movie, no parser). The heartbeat stopped about 4 s
    after `uiopen http://example.com/` and did not resume in 60 s (dbae144). So the app's audio pipeline is not the
    cause: the platform (iOS 4.2.1 on this phone, the jailbreak, the `uiopen` launch path, the ad-hoc signed binary) does
    not keep this app running in the background with audio. Not yet tested: a launch from SpringBoard's icon (not
    possible from the PC), and a test app with another signing. The flag was removed after the test.
  - The `uiopen` path does not deliver applicationWillResignActive (the log shows "leaving the foreground (background)"
    with no resign line). The Home button path does deliver it, and was not testable from the PC.
- What was built for it (kept, untested to a working result): a muted shadow of the video's audio (`PTPlayer`, the
  AudioQueue runs at volume 0 while the picture plays, so the app is an audio app at the moment it leaves the
  foreground); the shadow is unmuted before the movie is torn down; the audio session is set to MediaPlayback and made
  active again after the movie stops (`PTAudioPlayer reactivateSession`); the audio start retries while the output
  refuses (`startOutput`). The shadow costs a second audio stream while the video plays (two play answers per video).
- Not tested: the lock screen. The app keeps its remote-control registration (`beginReceivingRemoteControlEvents`).

Not verified on the device (no debug command reaches them): the ⋮ menu actions, subscribing and 登録チャンネル (subsfeed),
pull-to-refresh, a 10-minute memory run. Resident memory stayed at 9 to 15 MB through the tests above, and `dev.py crashes`
listed no new report.

## Round of 2026-12-12 (night): the mid-video switch, the controls, the transcode restart

The background-audio work above is closed: multitasking is off on this phone, and the muted shadow, the background-task
hand-off and the debug silence/heartbeat code are removed.

The switch to another video, seen on the device (`dev.py syslog`, 20:31:29, build with the shadow):
- `PTVIDEO ended VWMOAdnXKsw at -2423.9 of nan s` at 275.8 s of playback, then `PTAUTO next video 0Lb5cWPmMAc`.
- The server's transcode of that session was complete (450 segments, ENDLIST, exit 0 at 20:28:40); the segments are
  uniform (6.0 s) and the encoder log has no warning for it. So the server was not the cause at that moment.
- The same second `mediaserverd` finalized the movie's H.264 decoder. The shadow (a muted AudioQueue of the same video)
  was running with the picture, and `_AcquireHardwareCodec failed ('hwiu')` followed at the next video's start.
- Cause, as far as the logs show: the shadow shares the 3G's audio decoder with the movie. The movie then reports
  PlaybackEnded at a position that is not a position. The shadow is removed; nothing else in the app runs in parallel.

What the build does now (commits on iphone3g; CI 29 of 29 for each):
- No shadow: `startVideoAt` stops the audio; `PTAudioPlayer` has no mute. A movie that stops hands over to the audio at
  its position (`fallbackToAudioAt`), without a background task.
- Autoplay only at the real end: the movie's end (or the audio's) counts only when the position is within 2 s of the
  duration in the play answer (`streamDuration` / `info["duration"]`). Otherwise `PTAUTO skip (...)`: the same video
  starts again at the last usable position from its own play answer (same session), up to 3 times without progress;
  then the audio takes over at the position. A movie position that is NaN or negative is replaced by the last usable one
  (`videoPosition`). No duration in the play answer: no autoplay, the watch page shows its end.
- Lock: WillResignActive does not hand over at once. On the tick, a movie whose position has not moved for 1 s is handed
  over to the audio at that position; a moving movie is left alone. DidEnterBackground still hands over at once.
- Controls (`PTWatchController`): while the video plays, the transport (play, the 10 s buttons, time and seek bar) hides
  3 s after playback starts or after the last touch; a tap on the picture toggles it. Paused, loading, buffering, failed
  or ended, it stays visible.
- Fullscreen (superseded on 2026-12-13, night: PTFullscreen, see that round): the movie's system controls (`MPMovieControlStyleFullscreen`) were on only while it is fullscreen. Our
  overlay is not drawn over the system's fullscreen; the system hides those controls itself.
- Server (`bl.py`): a transcode that stopped (idle) or failed (killed) is started again by the next request for its
  master, playlist or segment, from the first segment never made (time `at` = the playlist's duration so far). The new
  run copies the upstream from the upstream segment start `k` at or before `at` (`-ss k` on both inputs, so the picture
  and the sound start at the same keyframe), numbers its segments from the first one (`-start_number`) and places `k` at
  `at` (`-output_ts_offset at`). The frames from `k` to `at` are shown again: at most one upstream segment (about 5 s).
  Its playlist is `runN.m3u8`; `index.m3u8` and the later runs are one event playlist when served (`_playlist`).
  Found with a synthetic run (ffmpeg 7.1.5 encoder): a restart that started at `at` itself let the picture and the sound
  start at different points, because each stream was shifted on its own. The 2-slot limit (`MAX_RUNNING`) and the watchdog are unchanged; a restart that
  finds both slots busy answers 503. A capped session still answers 410; at most `RUNS_MAX` runs per session.

Device check of this round (build 221a4aa, CI 29 of 29; `dev.py syslog` and `ctl.py`, 21:00 to 21:17):
- Long play, VWMOAdnXKsw (45 min), 21:03:22 to 21:13: the movie stopped by itself at 342.2 s of 2700 s. The server's
  transcode of that session was complete and its segments are all 6.000 s, with no encoder warning. The build did not
  jump: `PTAUTO skip (movie ended at 342.2 of 2700.0 s): resume 1 of 3 at the same position`, then the same video playing
  from 342.2 s. The shadow build ended at 275.8 s on the same video and did jump. Why the movie stops is not known; the
  gate and the resume are what is verified.
- Kill, 2exWEKrUjro (10 min), 21:13:54: the encoder was killed (exit 137) after 5 segments. The next request got
  `bl: restart d747 at segment 6 (36.036 s, from upstream 31.965 s), run 2`, and that run ended with ENDLIST (99 segments).
  The phone kept playing the same video (currentTime 73 s at 21:15).
- Real end, Q9YQR9f45fA (13 s): `PTVIDEO ended ... at 12.9 of 13.0 s`, then `PTAUTO next video`.
- Controls: paused, the transport shows (paused.png); 7 s after play it is hidden (playing_after_play.png). The close
  chevron stays visible, as the way to leave the page.
- Production, before the upstream-start change: session K7B1 was killed by the host twice (exit 137, at 174 s and at
  1590 s). The server restarted it from segments 29 and 265, and the third run ended with ENDLIST (386 segments).
- Fullscreen: on, the movie kept playing. Off (build 221a4aa): the stop came with reason 2 (MPMovieFinishReasonUserExited),
  which the code took as an error, and the audio took over at 36.8 s. Build 0e0c3d5: `PTVIDEO movie stopped: reason 2, end
  0, fullscreen before 1, restartable 1`, then `PTVIDEO back from fullscreen at 30.6 s`, and the picture played again from
  30.6 s in the same session (21:28, 2exWEKrUjro).
- Not run by the orchestrator: the lock screen (see the report).

Later round (the picture tap, and the lock on this phone; builds 87bf677 and a292ab5):
- A tap on the picture did nothing while playing: the movie's view takes the touches of its own area on this OS, so the
  gesture on the picture's container never fired. A clear tap catcher now lies over the picture, above the movie's view
  and below the transport and the close button. Its tap is the same toggle as `ctl.py tappicture`. Each show or hide is
  logged as `PTCONTROLS show|hide (reason)`. The auto-hide acts only on a change of the playing state.
  Checked on the device (22:06 to 22:08): hidden 3 s after the start (`PTCONTROLS hide (timer)`); `tappicture` gives the
  hit-test view `tap catcher` at the picture's top right, then `show (tappicture)`; `tapplay` pauses through the play
  button's action (state 4), plays again, and hides 3 s later. Fullscreen: on, pause and play respond, and off resumes in
  place (`movie stopped: reason 2`, `back from fullscreen at 68.3 s`). A finger on the picture is not something the tools
  can send: a real tap shows as `PTCONTROLS show (tap)` in the log.
- Lock on a phone without multitasking: a resign or a background does not hand over to audio. The log line is
  `PTVIDEO lock/resign: keep playing (no multitasking)`. `uiopen` gives the same notification sequence as the lock
  (`leaving the foreground (background)` with no resign line, 22:09:45), and the code path is a no-op there. The process
  stopped logging within about 2 s of that, and a new PID started at the next launch. The audio-only case (22:11:30) stopped
  the same way. So no code path here keeps sound going after the app leaves the foreground: the lock needs a retest.
- `UIApplicationExitsOnSuspend`: removed in 87bf677 and put back in a292ab5. The notifications are the same with and
  without it, so it is not the cause.
- Open: the build the user confirmed (008e290) handed off to audio at WillResignActive, and this change removes that
  hand-off on this phone. If the retest shows the lock as resign-only with silence, the resign-active hand-off is the one
  to bring back; the background one stays a no-op. Superseded by the round of 2026-12-13 (evening): the hand-off is back at WillResignActive, without the multitasking gate.

## Round of 2026-12-12 (late): Google sign-in on the 3G (device code, the account's data)

Built (the server is unchanged; the routes are the ones in srv/podtube/api.py):
- `PTAccount` (App/Services): the tokens in `Application Support/com.podtube.iphone3g/account.plist`, mode 0600 (no
  keychain on the fake-signed build). A token with less than 90 s left is refreshed first, one refresh at a time. A
  refresh answered `revoked` signs out here. Sign-out deletes the file and revokes the refresh token at Google (best
  effort). A debug demo (memory only, no account requests). Posts `PTAccountChangedNotification`, and
  `PTAccountActionFailedNotification` when a write is refused (the root shows the toast).
- `PTAPI`: the token goes in `X-PT-Token` (`callMethod:...token:`). The account calls: device code, poll, refresh, revoke,
  profile, subscriptions, channels, watch state, like, subscribe, editplaylist (WL), track start and end. The home request
  carries the token when a valid one is held.
- `PTSignInController` (App/UI): the code, the verification URL as text, a copy button. It polls at the server's interval
  (`slow_down` adds 5 s) and ends at approval, denial, expiry, or failure. Leaving the screen cancels the polling.
- Settings: the account section first (sign in, or the name and sign out). マイページ: the account block on top, and the
  profile card shows the account's name and handle.
- While signed in: the watch page's like and dislike pills (state from `acct/watchstate`), subscribe on the watch and
  channel pages, Watch later (WL), and the account's channels merged into 登録チャンネル at sign-in. A refused write puts
  the local state back and shows the toast.
- History (`PTAccountHistory`): `track/start` when a play starts, `track/end` when it stops or ends (only for at least 5 s
  watched; three refusals in a row pause it for ten minutes). A guest and the demo send nothing.
- Debug: `open signin`, `demoaccount on|off`, and `closemini` in the command table; the state JSON has `account`
  {signedIn, demo} (flags only, never a token).

Device check (builds 3859f86 and fe7655d; fe7655d is 5448fb1, the profile card, plus these docs):
- Launch: state `account` {signedIn false, demo false}.
- マイページ as a guest: the sign-in button and its hint (`10-library-guest.png`).
- `demoaccount on`: マイページ shows デモ ユーザー and @demo with ログアウト (`11-library-demo.png`; on fe7655d the profile card under it shows the same name: `40-library-card-demo.png`).
  Settings shows the
  アカウント section: ログイン中 and ログアウト (`12-settings-demo.png`). 登録チャンネル shows the three demo channels
  (`13-channels-demo.png`); `demoaccount off` removes them (`14-channels-after-demo-off.png`).
- `open signin`: the server gave a code (`PTSIGNIN code given (polls every 5 s)`), and the screen shows the code and
  https://www.google.com/device (`21-signin-code.png`). Nothing was approved. `back` popped the screen at 23:15:00 (the
  stack went back to マイページ, Settings). No account is signed in.
- Playback as a guest, with the new play hooks: `open watch dQw4w9WgXcQ` plays (audio 3, 10.7 s). `closemini` stops it
  and clears now-playing (`31-after-closemini.png`).
- Screenshots are in iphone3g/shots/ (git-ignored). The sign-in screenshot shows a device code: do not commit it.

Not verified on the device (needs a real sign-in by the user, not attempted):
- The approval itself, the token refresh, the revocation, and sign-out at Google.
- Likes, subscribe, and Watch later with the account; the account's channels merged at sign-in.
- Track start and end for a signed-in play (a guest's play returns at once).
- The watch page's like pills while signed in.

CI: 3859f86, f20317e, and fe7655d: `RESULT: PASS (0 of 29 gates failed)`. The run for 5448fb1 was cancelled by the
  docs push after it (runs on the branch cancel each other); its code is the one in fe7655d.

## Round of 2026-12-13: the crash after a sign-in, the first Home load, the chevron

### The crash after a sign-in (SIGBUS, crash-233914.plist, 23:39:14)

The report: EXC_BAD_ACCESS (SIGBUS), KERN_PROTECTION_FAILURE at 0x11, thread 0, 1-3 s after the approval. The binary UUID
in the report (8f88ec1c404832988bb23e2596f4445c) is the one in the fe7655d IPA, so the symbols are from that build.

Symbolication (tools: `iphone3g/tools/macho_sym.py` for the app binary, `iphone3g/tools/cache_sym.py` for the system
frameworks; both are stdlib only; `python -I tools\macho_sym.py IMAGE --uuid` checks the UUID first):
- The app's main thread has only `_main+68` and `start+32` below UIKit. The app code that scheduled the work is not on the
  stack: the frames come from the run loop.
- The system frameworks are not files on iOS 4.2.1: they are in `/System/Library/Caches/com.apple.dyld/
  dyld_shared_cache_armv6`. It was pulled read-only (`dev.py pull --afc2`), and the UIKit and QuartzCore UUIDs match the
  report (14ec6c92..., 77cd91ff...).
- The stack, innermost first: objc_msgSend, called from `-[UINavigationController navigationTransitionView:
  didEndTransition:fromView:toView:]+192`; `-[UINavigationTransitionView _notifyDelegateTransitionDidStopWithContext:]`;
  `_cleanupTransition`; `_navigationTransitionDidStop`; `-[UIViewAnimationState sendDelegateAnimationDidStop:finished:]`;
  `-[UIViewAnimationState animationDidStop:finished:]`; QuartzCore `run_animation_callbacks`; the CFRunLoop; `-[UIApplication
  _run]`; `_UIApplicationMain`; main.
- The selector in r1 is `view` (the string at UIKit's methname). The receiver (r0 = 0x002d4980) is a freed controller: the
  navigation transition asks the popped controller for its view when the animation stops.

Cause: PTRouter's `pushController:from:` takes ownership of its argument (it releases it after the push). The Settings row
and the マイページ button passed `[[[PTSignInController alloc] init] autorelease]`, so the stack's reference was the
autorelease pool's. The controller was freed at the end of that run loop pass while the stack still held it. The approval
popped it 1-3 s later, when the animation's completion ran (the main thread was busy with the post-approval sync). The
debug `open signin` used the correct ownership, so the tests never hit it.

Fix (e2119a9): one entry point `PTSignInController pushFrom:` (alloc, no autorelease) for all three entries; the approval
pops on the next run loop pass, and only if the screen is still on top; `cancelPreviousPerformRequests` in dealloc. Audit
of the same path: マイページ's header is rebuilt on the next pass (it was rebuilt inside the sign-out tap, which freed the
button in its own action); the Settings sign-out reloads its rows on the next pass; a demo sign-out only leaves the demo
(it used to clear the saved sign-in). The demo, the timers and the other pushes were checked and are fine.

Verification on the device (without a real login; the real account stayed signed in, nothing was signed out or written):
- `ctl open signin`, `back`, `open signin`, `signinsim`, and `open settings` + `open signin` + `signinsim`, repeated 10
  times (a loop of ctl calls, with the stack read by `state` after each step): 30 sign-in screens pushed and popped, 20
  simulated approvals (demo data); the stack came back each time. `dev.py crashes` lists no report after 233914.
- The crash itself was not reproduced on the old build: reaching the guest entry points needs a sign-out, which was not
  allowed on the real account. The cause rests on the symbolicated frames and the ownership code.

### The first Home load (the guest feed after a launch)

Cause: the account was restored after the window was shown (`start` came after `makeKeyAndVisible`), and the first home
request read `currentToken`, which is nil while the saved access token is expired. The home feed did not reload when the
account changed.

Fix (ce1374b, bedafc8): `start` runs before the first screen. `PTAccount readyWithTimeout:` gives the token (refreshed
first if needed) or the reason; Home and Shorts wait for it (6 s at most; a failed refresh or the timeout gives the guest
feed); `PTHOME first load as account|guest (reason)`; `homeMode` in the state. Home and Shorts load again when the mode
changes; 登録チャンネル loads again on any account change; a successful token refresh posts the account change, so a feed
that fell back to guest loads again when the token is back.

Verification (bedafc8): a real cold start (the app was stopped, then `uiopen`): `PTACCOUNT saved sign-in found`, then
`PTHOME first load as account (token)`; `homeMode` account; the Home screenshot (80-home-after-relaunch.png). `demoaccount on`:
`PTHOME mode is guest (was account): loading again`, `PTHOME load as guest (demo)`, `PTSUBS account changed`;
`demoaccount off`: the same back to account. マイページ updated while it was on screen (84-mypage-demo-live.png). Shorts:
`PTSHORTS load as account (token)`. Not exercised: the refresh path (the saved access token was still valid at the
relaunch), and the timeout and failed-refresh fallbacks (code only).

### The chevron

The chevron (leave to the mini player) is in the transport's fade: `setControlsShown:` sets its alpha and touch with the
transport, and the debug state has `chevronVisible`. Verified (bedafc8): playing 12 s, chevron false (70-watch-playing-
chevron-hidden.png); `tappicture`, chevron true (71); paused by `tapplay`, chevron true (72); playing again, chevron false
after 5 s (73).

### Builds

- e2119a9 (the crash fix, signinsim): CI 29/29.
- ce1374b (the chevron, the Home wait): CI failed (PTSubscriptionsController used the account notification without
  importing PTAccount.h); fixed in bedafc8. bedafc8: CI 29/29, the device build for the checks above.

## Round of 2026-12-13 (afternoon): channel avatars, the seen list on refresh, the account lists, historyoff

(The debug-build default of historyoff described below is superseded by the evening round: the setting is persisted and
defaults to off. See the next section.)

Asked: (1) Home, signed in and guest: channel avatars, as the original's channel directory does it. (2) Home refresh should
change the videos: the shown videos go out as `seen`, with `fresh` on a pull-to-refresh. (3) Signed in, マイページ's shelf and
rows, 履歴, 後で見る, 高く評価した動画 and 再生リスト come from the account, paged; read-only checks. (4) A rule from the
orchestrator: playing while signed in records the play in the real account's history. Turn recording off before any playback
test (the app had no 履歴を保存しない setting, so `ctl.py historyoff on|off` was added), and report every video that was played
while signed in with recording on.

Comparison (the original iOS 12 app; the 3G build before this round, c7c6db5; now, 725c2e6):

| | original (iOS 12) | before (c7c6db5) | now (725c2e6) |
|---|---|---|---|
| Channel icons | ChannelDirectory: name to id and icon, learnt from the subscriptions, the history and the items; owner lookups, two in flight, newest row first, 40 pending, a failure retried after 120 s; saved | a row took the icon from its feed only; the TV rows and some web layouts had none | PTChannelDirectory with the same limits (800 names saved); the owner lookup for a shown row without an icon; the icon is drawn when it arrives |
| Seen videos | HomeSeen: the videos shown on screen (600) plus the local history | the last 50 watched ids, sent with `fresh: NO` | PTHomeSeen: the shown rows (600) plus the local history ids, sent as `seen`; a pull-to-refresh sends `fresh: true` |
| Refresh | FreshFeed: the seen videos are demoted; up to three more pages when fewer than 12 are new | the server got no shown list, so a refresh changed little | the same rules, done by the server (`fresh_home`) |
| Account lists | AccountViews: FEhistory, VLWL, VLLL, FEplaylist_aggregation, paged | マイページ showed this device's history; no liked or playlist rows; the `tv` continuation sent no token | the four account pages, paged with the account's continuation (token); the shelf is the account's history when signed in |
| History recording | PlayHistoryReporter: track start and end; a pause of 600 s after failures | the same calls | the same calls; the Settings switch 履歴を保存しない stops them (persisted, default off: see the evening round) |

Found by reading, then on the device:
- The account lists never asked the account. The feed base does not load by itself, and the list controller had no first-load
  trigger. On the device the history list showed its empty message with count 0, while the shelf (which asks explicitly)
  had 10 items. Fixed in 44ff500 (the list loads when it appears).
- The `tv` continuation sent no token (read in PTAPI continuation:endpoint:), so a second page of an account list would fail.
  Fixed in 502d5de; on the device the history list grew from 15 to 45 rows (three continuation pages) in 44ff500.
- A Home refresh sent the last 50 watched ids with `fresh: NO` (HEAD's PTHomeController).

Device evidence (the real account signed in, demo off, unless stated):
- Builds: 502d5de (CI 29/29), 44ff500 (CI 29/29), 725c2e6 (CI 29/29; deployed, and the checks below are on it unless marked).
- Avatars, signed in (725c2e6, after scrolling): `homeAvatars` videos 23, shown 6, withAvatar 6; `channelLookups` sent 6, ok 6.
  home-final-d.png shows the icons drawn on two cards.
- Avatars after a refresh (725c2e6): shown 3, withAvatar 2; lookups sent 12, ok 10, error 2. The two errors are retried after
  120 s, as designed. Their cause is not in the logs (the build logs no error code).
- Avatars, guest (725c2e6, demo on): videos 52, shown 13, withAvatar 13; the icons came with the feed (home-guest-final.png).
  On 502d5de the first guest screenshot showed grey placeholders, and the icons were drawn after loading (home-guest.png,
  home-guest-b.png).
- Refresh (725c2e6): `PTHOME refresh: top10 changed 9 of 10, shown before 0 of 10`, then `top10 changed 10 of 10, shown before
  0 of 10`. On 44ff500: 5, 7 and 5 of 10. On 502d5de: 5 and 8 of 10. A refresh marks the cells it shows: homeDisplayed 2 to 4,
  homeSeen 15 to 17 (44ff500).
- Lists (44ff500): 履歴 15 items on the first page, 後で見る 15, 高く評価した動画 15, 再生リスト 2 (the system lists LL and WL).
  履歴 paged: 15 rows, then 45 after three more pages. The shelf on マイページ: 10 items.
- Signed out, as the demo shows it (no account request): マイページ shows this device's history; 高く評価した動画 says that a
  sign-in is needed; 履歴 is the local list with 3 rows (demo-mypage.png, demo-liked.png, demo-history.png).
- Crashes: none newer than PodTube3G_2026-12-12-233914 (`dev.py crashes`).

Plays while signed in with recording on (for the user to remove from their YouTube history):
- dQw4w9WgXcQ, one play, in the chevron test on 2026-12-13 (the phone's clock): started about 00:08:36 (12 s before the
  screenshot at 00:08:48), paused with the play button at about 00:09:02, playing again at 00:09:11. Its track start is in the
  account's history: it is the sixth entry of the first page (newest first). The five entries above it were not played by
  this work. How the play ended is not recorded, so the track end may not have been sent.
- No other play was made while signed in. The guest play of 2026-12-12 at 23:15 came before the sign-in was approved (about
  23:39 on 2026-12-12: the crash report at 23:39:14 followed the approval by 1 to 3 s).

Not verified (and why):
- `historyoff` was not exercised by a playback: this round had none (read-only checks, by request). Its default is on in a debug
  build, so no play on this phone is recorded now. The next playback test must check that `trackStarts` stays 0, that
  `trackSkipped` counts the calls, and that the log has `PTACCOUNT track start skipped (historyoff)`.
- Watch later and liked videos: only their first pages were read (paging was checked on history only).
- The state's `shelf` counts the account's shelf. In the demo the shelf strip shows this device's history, while `shelf` is 0.
- The lock-screen retest (008e290) is still the user's.

## Round of 2026-12-13 (evening): 履歴を保存しない as a persisted setting (default off = recording on)

The afternoon's debug-build default turned recording off on every launch, so the orchestrator's `historyoff off` was lost at
the next start. Replaced by a persisted setting that defaults to off:
- `PTSettings historyPaused`: NSUserDefaults `PTHistoryPaused`. An absent key means NO (recording on). Written with
  synchronize, so a kill right after a change keeps it.
- Settings > Data, the first row: 履歴を保存しない, with the English label "Pause history" (the original's string).
- The original (checked in `Core/PlayHistory.swift`, `App/PlayerManager.swift`, `App/Store.swift`, `App/SettingsViewController.swift`,
  `App/Theme.swift`): the switch gates the local play history (`Store.addHistory`), the recent searches (`addSearch`), and
  the reporter's track start (`PlayerManager`). The reporter's end only follows an open session, so no end is sent when
  paused. The original still moves the position of an entry that already exists (`updateProgress` is not gated).
- Here, while the switch is on: `PTLibrary recordPlayback:` and `savePosition:` write nothing (no entry, no position), so
  the play, the stop, and the watch page's title fill-in are all covered; `PTSearchController` keeps no recent search; and
  `PTAccountHistory` sends neither acct/track start nor end. An open play's end is not sent either: the original would
  still finish a play that was open, this build stops it, as the brief asked.
- The debug default is gone. `ctl.py historyoff on|off` sets the same setting. The state has `historyPaused`,
  `trackStarts`, `trackEnds`, and `trackSkipped` (`historyOff` is removed).

Device check (build 09a342e: CI 29/29, run 49070960274; the app was not running before the deploy):
- After the deploy, one `uiopen` (a cold start): `historyPaused` false, account signed in, `homeMode` account, `trackStarts`
  0, audio idle. Settings > Data (settings-400.png): 履歴を保存しない with its switch OFF, above 画像キャッシュを消去 and
  視聴履歴を消去.
- Round trip with real cold starts (`dev.py sh "killall PodTube3G"`, then `killall -0 PodTube3G` reports no matching
  process, then `uiopen`): `historyoff on` (the switch is ON on screen: settings-on-400.png); kill; relaunch (process 4270 to
  4325): `historyPaused` true, so it persisted. `historyoff off`; kill; relaunch: `historyPaused` false. The phone ends with
  recording on (settings-final-off.png, after the last relaunch).
- No playback in this check. `trackStarts` and `trackSkipped` were 0 after every launch.
- Not exercised on the device: the local-history gates (they are in the code paths above and were checked by reading; a
  play or a search would exercise them, and neither was run).

## Round of 2026-12-13 (evening): the mid-video reloads, the VOD playlist, the lock hand-off again

Root cause of the reloads (device and server): the baseline playlist was an EVENT playlist (`PLAYLIST-TYPE:EVENT`, no
`ENDLIST`), answered once two segments existed. The encoder runs about 27 times realtime, so the playlist reached `ENDLIST`
within seconds, but the phone had already read it as live: the movie ended at 42-48 s (13 Dec: yPYZpwSpKmA stopped at
48.2 s, DybP48xmOZY at 42.1 s, and oyjdbFia1hM was stopped and restarted at 24.0 s and 52.6 s; the logs show
`movie stopped: reason 0, end 1` and then `PTAUTO skip`).

Server (srv/podtube/bl.py, commit 952fd67):
- The playlist is a complete VOD playlist from the start: every segment listed with its duration (the upstream's own
  total), then `#EXT-X-ENDLIST`. The plan is written when the transcode starts (plan.json).
- Frame grid: a segment is round(6 x fps) frames, the keyframes are forced on that grid (`expr:gte(t,n*L-0.002)`, keyint
  = the frame count, scenecut 0), and the output is constant frame rate (`-r`, `-fps_mode cfr`, which fills a gap in the
  source). Measured: 450 of 450 segments of VWMOAdnXKsw (30 fps) decode to 180 frames each with 0 decode errors (the
  decoder's own counts; 5 killed by the host were re-run). A synthetic 24000/1001 source gives 144, 144, 144 and 48 frames.
- A restart (a seek, or a run that died) reads local playlists that start at the upstream segment, not an HLS seek point:
  ffmpeg's copy-seek landed one upstream segment early (restart at 60 matched 353.933 s, not 360.000 s). The video is
  offset by the difference of the two segment starts when the boundaries differ (`-itsoffset`; 1.5 s asked, 1.467 s
  measured: within a frame). Restarts at 33, 60, 111, 150, 200 and 250 match run A's frames at the same content time
  within a frame (198.000, 360.000, 666.000, 900.000, 1200.000, 1499.967 s).
- Open, not fixed: a restart's audio is 30-50 ms later than run A's (envelope cross-correlation, best lag +3 to +5 x 10 ms,
  AAC frame granularity). Inside the usual lip-sync tolerance; not sample-exact.
- The user agent is not sent to googlevideo any more: the default agent gets the same 200 and bytes, and a local playlist
  cannot take `-user_agent` (the fetch build refuses it).
- The host kills encoder processes now and then (`bl failed ... exit 137`; rc -9 in checks). A dead run restarts from the
  segment that is asked for, which costs one wait of 1.5-2 s on a restart.

App (iphone3g, commit 4487d9d; CI 29/29, run 49085735832):
- The movie hands over to the audio at WillResignActive again, without the multitasking gate that 87bf677 added. On this
  phone the gate meant the lock did nothing. DidEnterBackground is a no-op without multitasking (the lock hand-off has
  been made by then). `beginBackgroundTask` is restored from 008e290 and refused here, as expected.
- Logs: `PTVIDEO lock: to audio at X s` and `PTVIDEO unlock: to video at X s`. The "keep playing (no multitasking)" log is
  gone.
- `ctl.py locksim [SEC]` runs the lock now and the return SEC seconds later (6 by default). On the device: locksim at
  33.3 s (`lock: to audio at 33.3 s`), back at 34.8 s (`unlock: to video at 34.8 s`), picture resumed at 34.9 s.

Device check (build 4487d9d; deployed with `dev.py deploy`; 履歴を保存しない ON before the plays, OFF after):
- VWMOAdnXKsw: played from 0 to 234 s with the lock simulation at 33.3 s; then `seek 600` gave 614.8 s playing about 12 s
  later (the server's run was complete, so there was no wait). 0 `PTAUTO skip`, 0 `movie stopped`.
- 2exWEKrUjro (587 s): played to 230.3 s. 0 `PTAUTO skip`, 0 `movie stopped`, 0 stalls.
- Track calls: trackStarts 0, trackEnds 0, trackSkipped 2 (one per play). The setting ends OFF (recording on). The app is
  left running on the watch page, paused. No play was made with recording on in this round.
- Not exercised on the device: a seek that has to wait (the run had finished). The restart path was checked on the server
  instead (above). The lock itself (a real lock) is still the user's retest.

Deploy note: `python build\deploy.py --help` deployed (the script has no help flag; any argument other than --stage-only,
--base and --skip-checks deploys). The first VOD code went live that way, with the `-user_agent` bug, and it was replaced
within minutes. Use `--stage-only` to check, and `--skip-checks` for an install without the public checks.

Open:
- The lock with a real lock (the user's retest): the hand-off is what locksim tests, not the phone's own lock.
- The restart audio offset above (30-50 ms).
- The background-task log prints the DBL_MAX time left when the task is refused: cosmetic.
- The host's kills of encoder processes (exit 137): a run dies and the next request restarts it.

## Round of 2026-12-13 (night): fullscreen turns with the device

Asked: in full screen the picture follows the device (landscape left or right, and portrait); on the watch page with the
video playing, a turn to landscape goes full screen, and a turn back to portrait returns to the page at the same position,
still playing. The fullscreen button keeps working. Everything else stays portrait, and a turn on the other screens does
nothing. The original (iOS 12) turns the whole app: on phones a sideways device is full screen (RootViewController
`fullscreen = b.width > b.height`), and the fullscreen button forces landscape right (`setLandscape`, through
`UIDevice.orientation`). This port keeps the window portrait, which the custom root container relies on (on 4.2 no
child-controller rotation callbacks reach the page).

Built (commit 1b8fffe; CI 29/29, run 49090837075):
- `App/UI/PTFullscreen` (new): the device turns (UIDeviceOrientationDidChangeNotification, observed only while the watch
  page is on screen: `setOnScreen:`), debounced 0.4 s, face up or down, upside down and unknown do not count. Full screen,
  the picture is put into a black cover over the key window.
- The picture: `PTWatchController` moves its `videoArea` (the movie's view, the transport, the bottom strip) into the cover,
  lays it out at 480 x 320 (`layoutVideoArea:`, the page's own frames at 320 x 180), and turns it with
  `CGAffineTransformMakeRotation`. The chevron is hidden under the cover. On exit the picture goes back to the page at the
  page's size. The movie's view changes superview only: no reload.
- Turn direction: the window never turns, so the picture turns against the device. Device landscape left (UIDevice
  LandscapeLeft, home button on the right) shows the picture turned +90 degrees (clockwise on the screen); landscape
  right shows it -90. Portrait, the fullscreen button's case, shows it as landscape right (+90), the original's default.
  The debug names follow the device: `left` is the device turned with its home button on the right.
- The native fullscreen of MPMoviePlayerController is removed (`PTVideoPlayer setFullscreen:`). It stopped the movie on
  exit (reason 2) and the picture restarted, and it does not turn with the device in a portrait app.
- `PTPlayer pictureIsShown` and `pictureIsPlaying`: the automatic full screen needs the picture playing (or buffering). A
  fallback to audio (the lock, a page hidden, an error) ends full screen first (`pictureGone`).
- The status bar is hidden in full screen (`setStatusBarHidden:animated:`), and shown again on exit.
- Debug: `ctl.py orient portrait|left|right` (the same path as a device turn, settled after 0.4 s), `ctl.py tapfullscreen` (the
  button's action), `fullscreen on|off`; the state has `orientation`, `fullscreen` and `fullscreenAngle`.

Device checks on build 1b8fffe (deployed with `dev.py deploy`; 履歴を保存しない ON while the tests run):
- The state fields are there. On the watch page, `orient left` and `orient right` are applied (`PTFULLSCREEN device left
  (watch page 1, fullscreen 0)`), and nothing goes full screen, because the picture is not playing (the automatic rule).
- `tapfullscreen` with no picture is refused: `PTFULLSCREEN on: no picture on the watch page`, fullscreen stays false.
- Not done: any check with the picture playing. From about 17:46 YouTube answered every `play` from the server's address with
  "asked for a bot check" (the audio error is `error 7`), after this round's many test plays, and it had not cleared after
  about 40 minutes. Nothing could be played, so the playback checks (the full screen, the turns, the return at the same
  position, the fullscreen button in portrait, the controls after the return) are open.

Open:
- The picture's direction is checked by the sign of the transform and the device's turn names, not on the screen. The
  physical tilt test is the check; if the picture is upside down on a left tilt, flip the sign in `PTTurnFor`.
- The bot check: a `play` from the server is refused until YouTube lets it through again (the user's own plays see it too).
- The earlier note on the native fullscreen (the movie's system controls) is superseded by this round.

## Later the same night: the picture checks (dQw4w9WgXcQ) and the user's physical turns

The playback checks above are done on `dQw4w9WgXcQ` (Rick Astley, 213 s), which played when the other test videos were
refused by YouTube's bot check. Build 1b8fffe. 履歴を保存しない was ON for every play of these checks and OFF afterwards.
Nothing was recorded: the log has `PTACCOUNT track start skipped (history paused)` for the three plays that reached the track call (two of mine, one of the user's), and the checked process sent no track call (trackStarts 0, trackEnds 0).

Checks with the picture, through `ctl.py` (state read after each step; the position follows the wall clock):
- portrait -> left: fullscreen, angle +90, playing, position 29.9 s -> 35.9 s over 6 s.
- left -> right: fullscreen, angle -90, playing, 42.9 s (7 s on).
- right -> portrait: back on the page at angle 0, still playing, 51.4 s (9 s on). No reload.
- the fullscreen button in portrait: fullscreen, angle +90 (landscape right), chevron hidden. The button again: back.
- paused: a turn to landscape does not go full screen (fs false); play resumes at the same position.
- fullscreen: a tap shows the transport (controlsVisible true) and it hides again about 4 s later.
- Home (after `back`): turns left, right and portrait change only the reported orientation (watch page 0, fs false).

The user's own use of the phone, process 4834 (device clock, 19:20-19:23), read from the same log:
- a lock at 8.7 s (`lock: to audio at 8.7 s`), the app active again at 19:21:20 with the position at 22.4 s
  (`unlock: to video at 22.4 s`). The audio position moved on through the lock.
- device left: full screen by itself (+90); device portrait: back by itself. Twice.
- the fullscreen button in portrait: full screen at +90 (landscape right); the button again: back.

Open:
- Whether the picture was upright on a turn is not in the logs. It needs a look at the screen (on a left turn the picture
  should read the right way round). If it is upside down, the sign in `PTTurnFor` is the one line to flip.
- `fullscreenAngle` reports float noise (90.000002); round it in the next build.
- VWMOAdnXKsw and 2exWEKrUjro were refused by YouTube's bot check (about 17:46 to 19:28); dQw4w9WgXcQ played. Whether the
  refusal is per video or per address is not known.
