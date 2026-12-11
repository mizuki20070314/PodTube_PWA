# Building PodTube for iPhone 3G (armv6, iOS 4.2)

The app is built on Linux only. CI (`.github/workflows/iphone3g.yml`, `ubuntu-24.04`) is the
reference build; the same steps work on any Ubuntu 24.04 machine.

## What gets built

| Output | Contents |
|---|---|
| `out/PodTube3G.ipa` (artifact `PodTube3G-ipa`) | `Payload/PodTube3G.app/`: armv6 binary, `Info.plist`, `Icon.png`, `PkgInfo` |
| `out/report.txt` (artifact `report.txt`) | `lipo`, `otool -hv/-l/-L`, `nm -u`, `ldid -e/-h` output, a parsed summary, and the gate results |

The binary is a thin `armv6` `MH_EXECUTE`, `LC_VERSION_MIN_IPHONEOS 4.2.0`, entered through
`LC_UNIXTHREAD` (crt1.3.1.o). It is ad-hoc signed with `ldid -S -Hsha1`, so the code signature
has a single SHA-1 CodeDirectory.

## Pinned inputs

All pins live in the `env:` block of `.github/workflows/iphone3g.yml`. The workflow also builds
its cache keys from them.

| Component | Pin |
|---|---|
| clang | Ubuntu 24.04 `clang-18` (18.1.3) |
| libdispatch + BlocksRuntime | `tpoechtrager/apple-libdispatch` `75d416fb…` (main) |
| cctools-port (ld64-957.1, arm-apple-darwin11) | `tpoechtrager/cctools-port` branch `1035.1.102-ld64-957.1`, `7c795a05…` |
| ldid | `ProcursusTeam/ldid` `v2.1.5-procursus8`, `linux_x86_64`, sha256 `d7d8c8b0…` |
| SDK | `iPhoneOS4.3.sdk` from `EachAndOther/Legacy-iOS-SDKs` commit `f188cd4e…`, archive sha256 `39aba7ca…`, tree digest `48580c14…` (`tools/tree_digest.py`) |

Why iOS 4.3: the iOS 5.0 and 5.1 SDKs from `growtopiajaw/iPhoneOS-SDK` have armv7-only
`UIKit`, `MediaPlayer` and `QuartzCore`, so an armv6 app cannot link against them. The 4.3 SDK
has armv6 slices for every framework the app uses. The archive is a community mirror of
Apple's SDK; it is only used at build time and cached, and it is never uploaded as an artifact.

## Toolchain and checks

1. `tools/build-toolchain.sh <prefix>` builds libdispatch (CMake + Ninja), then cctools-port
   (`./configure --target=arm-apple-darwin11`), then installs the pinned ldid. The stamp file
   `<prefix>/.pt-toolchain-stamp` records the pins. When it matches, nothing is rebuilt, but the
   ldid hash and the tool binaries are still checked.
2. `tools/fetch-sdk.sh <dir>` checks the archive sha256 and extracts `iPhoneOS4.3.sdk`. On every
   run, cache hit or not, it checks that the link-time libraries exist, that every framework the
   app links has an armv6 slice (`tools/macho_tool.py archs --require armv6`), and that the tree
   digest matches `SDK_TREE_SHA256`.
3. `make` (in `iphone3g/`) compiles every `App/**/*.m` and `*.c` with
   `clang-18 -target armv6-apple-ios4.2 -arch armv6 -isysroot $SDK -miphoneos-version-min=4.2 -mno-thumb -fno-objc-arc -O2`.
   It links `crt1.3.1.o` and the objects with cctools' `arm-apple-darwin11-ld` directly, against
   the frameworks Foundation, UIKit, CoreGraphics, QuartzCore, MediaPlayer, AudioToolbox,
   SystemConfiguration and CFNetwork, plus `-lobjc -lSystem -lgcc_s.1 -lz`. It signs with ldid,
   packages the IPA, and runs the gates. `make linktest` runs first: it links
   `tools/linktest/div.c` the same way and fails unless the eight libgcc division helpers
   (`__udivsi3`, `__modsi3`, `__udivdi3`, ...) bind to `libgcc_s.1.dylib`.
4. `tools/macho_tool.py report` parses the binary with the standard library only. It fails the
   build unless:
   - there is one armv6 thin `MH_EXECUTE`, not PIE;
   - `LC_VERSION_MIN_IPHONEOS` is 4.2.0 and there is no `LC_BUILD_VERSION`, `LC_MAIN`,
     `LC_VERSION_MIN_MACOSX`, `LC_RPATH`, `LC_DYLD_CHAINED_FIXUPS` or `LC_DYLD_EXPORTS_TRIE`;
   - `LC_UNIXTHREAD` exists and its PC is inside `__TEXT`;
   - there is no `__DATA_CONST` segment and no `__objc_methlist` section;
   - every dylib lives under `/usr/lib` or `/System/Library/Frameworks`;
   - no import is one of the iOS 5+/6+ ObjC ARC/runtime entry points (`_objc_retain`,
     `_objc_autoreleasePoolPush`, `_objc_loadWeak*`, `_objc_msgSend$*`, `_objc_opt_*`, ...);
   - `___udivsi3` and friends, if imported, bind to `libgcc_s.1.dylib`;
   - the code signature has one CodeDirectory with hashType 1 (SHA-1), and `ldid -h` agrees.

## Build locally (Ubuntu 24.04)

```sh
sudo apt-get install -y clang-18 cmake ninja-build libbsd-dev uuid-dev zlib1g-dev make g++ zip unzip curl python3 git
export TOOLCHAIN_REV=2
export LIBDISPATCH_REPO=https://github.com/tpoechtrager/apple-libdispatch.git LIBDISPATCH_BRANCH=main \
       LIBDISPATCH_SHA=75d416fbffb9ef05e94559d193917ffb007c6f0d
export CCTOOLS_PORT_REPO=https://github.com/tpoechtrager/cctools-port.git \
       CCTOOLS_PORT_BRANCH=1035.1.102-ld64-957.1 CCTOOLS_PORT_SHA=7c795a0577400813459beed403ac1399197cd9a5
export LDID_VERSION=v2.1.5-procursus8 LDID_SHA256=d7d8c8b06ec913b2778e3e2e0306b5383e83fafe994a3f8acf25f4a525e2a9e9
export SDK_NAME=iPhoneOS4.3.sdk \
       SDK_ARCHIVE_URL=https://codeload.github.com/EachAndOther/Legacy-iOS-SDKs/zip/f188cd4e635c290c8a041ce857981c3d1baebdc9 \
       SDK_ARCHIVE_PREFIX=Legacy-iOS-SDKs-f188cd4e635c290c8a041ce857981c3d1baebdc9 \
       SDK_ARCHIVE_SHA256=39aba7cafaf19014521df0c1a458aef246ef26a5b4fa930ec14606851787b3ad \
       SDK_TREE_SHA256=48580c141fc2ef3f3d08faab4d79c330141085b4af0a1f4dce3b7d658b486519

bash iphone3g/tools/build-toolchain.sh "$HOME/pt-cache/toolchain"
bash iphone3g/tools/fetch-sdk.sh "$HOME/pt-cache/sdk"
make -C iphone3g SDK="$HOME/pt-cache/sdk/$SDK_NAME" TOOLDIR="$HOME/pt-cache/toolchain/bin" CLANG=clang-18 OUT=out
```

The outputs are in `iphone3g/out/`: `PodTube3G.ipa` and `report.txt` are the deliverables.
`make clean` removes `out/`.

To syntax-check the Objective-C on another OS, use any clang that has the ARM backend with the
same `-target`, `-isysroot`, `-fno-objc-arc` and `-fsyntax-only` flags. Linking and the gates
need the Ubuntu steps above.

## Updating a pin

- Change the value in the workflow `env:` block and in this file. Bump `TOOLCHAIN_REV` if only the
  toolchain changed. The cache keys and stamp files then change, so the next run rebuilds.
- `CCTOOLS_PORT_SHA` and `LIBDISPATCH_SHA` are checked against the branch head at clone time; a
  mismatch fails the job.
- The SDK archive sha256 is checked on every download. If GitHub regenerates the codeload zip,
  the job fails and the new hash must be re-pinned after checking the contents.
- `SDK_TREE_SHA256` must be re-pinned whenever the SDK changes. With the pin unset, the SDK step
  fails and prints the digest it computed.

## Known limits

- The gates check the file format and the dyld-relevant load commands. They do not prove that
  iOS 4.2.1 accepts the binary. That needs a device run.
- `objc_msgSendSuper2`, `objc_msgSend_stret` and `objc_setProperty` are imported. They are
  exported by the SDK's iOS 4.3 `libobjc.A.dylib`, but the device runs 4.2.1.
- ldid writes a CodeDirectory version 0x20400. The iOS 4 kernel is not checked here.
