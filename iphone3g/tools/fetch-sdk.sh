#!/usr/bin/env bash
# Fetch the pinned iOS SDK into <dest>/<SDK_NAME> and verify it on every run.
#
# The SDK is iPhoneOS4.3.sdk from EachAndOther/Legacy-iOS-SDKs (a mirror of the SDK
# shipped with Xcode 4.x). The iOS 5.0/5.1 SDKs in growtopiajaw/iPhoneOS-SDK have
# armv7-only UIKit, MediaPlayer and QuartzCore, so an armv6 app cannot link against them.
#
# Checks on every run: the link-time libraries exist, the armv6 slices we link against
# are present, and the digest of the whole tree (tools/tree_digest.py) matches the pin.
# On a cache miss the zip is downloaded and its sha256 is verified before extraction.
#
# Required environment (pinned in .github/workflows/iphone3g.yml):
#   SDK_NAME              iPhoneOS4.3.sdk
#   SDK_ARCHIVE_URL       zip of the source repository at a pinned commit
#   SDK_ARCHIVE_SHA256    sha256 of that zip (lowercase hex)
#   SDK_ARCHIVE_PREFIX    top-level folder inside the zip (<repo>-<commit>)
#   SDK_TREE_SHA256       tree digest of the extracted SDK (lowercase hex)
# Usage: fetch-sdk.sh <dest-dir>
set -euo pipefail

: "${SDK_NAME:?}" "${SDK_ARCHIVE_URL:?}" "${SDK_ARCHIVE_SHA256:?}" "${SDK_ARCHIVE_PREFIX:?}"
dest="${1:?usage: fetch-sdk.sh <dest-dir>}"
here="$(cd "$(dirname "$0")" && pwd)"
sdk="$dest/$SDK_NAME"
stamp="$sdk/.pt-archive-sha256"

if [ -f "$stamp" ] && [ "$(cat "$stamp")" = "$SDK_ARCHIVE_SHA256" ] && [ -d "$sdk/usr/lib" ]; then
  echo "SDK cache hit: $sdk"
else
  work="$(mktemp -d)"
  trap 'rm -rf "$work"' EXIT
  echo "== downloading $SDK_NAME ($SDK_ARCHIVE_URL)"
  curl -fsSL --retry 3 --retry-delay 5 -o "$work/sdk.zip" "$SDK_ARCHIVE_URL"
  echo "$SDK_ARCHIVE_SHA256  $work/sdk.zip" | sha256sum -c -
  # Info-ZIP unzip restores the SDK's symlinks (libz.dylib -> libz.1.2.3.dylib etc.).
  unzip -q "$work/sdk.zip" "$SDK_ARCHIVE_PREFIX/$SDK_NAME/*" -d "$work/x"
  rm -rf "$sdk"
  mkdir -p "$dest"
  mv "$work/x/$SDK_ARCHIVE_PREFIX/$SDK_NAME" "$sdk"
  printf '%s' "$SDK_ARCHIVE_SHA256" > "$stamp"
fi

# Link-time inputs must exist (symlinks must resolve).
for f in usr/lib/libSystem.dylib usr/lib/libobjc.dylib usr/lib/libz.dylib usr/lib/libgcc_s.1.dylib usr/lib/crt1.3.1.o; do
  if [ ! -e "$sdk/$f" ]; then
    echo "SDK is missing $f" >&2
    exit 1
  fi
done

# Every armv6 slice the app links against.
fw=""
for name in Foundation UIKit CoreGraphics QuartzCore MediaPlayer AudioToolbox SystemConfiguration CFNetwork; do
  fw="$fw $sdk/System/Library/Frameworks/$name.framework/$name"
done
# shellcheck disable=SC2086
python3 "$here/macho_tool.py" archs --require armv6 \
    "$sdk/usr/lib/crt1.3.1.o" "$sdk/usr/lib/libSystem.B.dylib" "$sdk/usr/lib/libgcc_s.1.dylib" \
    "$sdk/usr/lib/libz.1.2.3.dylib" "$sdk/usr/lib/libobjc.A.dylib" $fw

# Content check of the whole tree, cached or freshly extracted (see tools/tree_digest.py).
got_tree="$(python3 "$here/tree_digest.py" "$sdk")"
if [ -z "${SDK_TREE_SHA256:-}" ]; then
  echo "SDK_TREE_SHA256 is not pinned. Computed tree digest: $got_tree" >&2
  exit 1
fi
if [ "$got_tree" != "$SDK_TREE_SHA256" ]; then
  echo "SDK tree digest $got_tree does not match the pin $SDK_TREE_SHA256" >&2
  exit 1
fi
echo "SDK ready: $sdk (armv6 slices verified, tree digest $got_tree)"
