#!/usr/bin/env bash
# Build the iPhone 3G toolchain into <prefix>/bin (run on Ubuntu 24.04):
#   * cctools-port for arm-apple-darwin11: ld (ld64-957), otool, nm, lipo, ar, ...
#     pinned by commit SHA; libdispatch and BlocksRuntime come from apt;
#   * ldid: ProcursusTeam's prebuilt Linux x86_64 binary, pinned by sha256.
#
# Idempotent: when <prefix>/.pt-toolchain-stamp already matches the pins, nothing is
# rebuilt, but the ldid hash and the tool binaries are still verified.
#
# Required environment (pinned in .github/workflows/iphone3g.yml):
#   TOOLCHAIN_REV  CCTOOLS_PORT_REPO  CCTOOLS_PORT_BRANCH  CCTOOLS_PORT_SHA
#   LDID_VERSION   LDID_SHA256 (lowercase hex)
# Optional: CLANG_CC (default clang-18), CLANG_CXX (default clang++-18).
# Usage: build-toolchain.sh <prefix>
set -euo pipefail

: "${TOOLCHAIN_REV:?}" "${CCTOOLS_PORT_REPO:?}" "${CCTOOLS_PORT_BRANCH:?}" "${CCTOOLS_PORT_SHA:?}"
: "${LDID_VERSION:?}" "${LDID_SHA256:?}"
prefix="${1:?usage: build-toolchain.sh <prefix>}"
cc="${CLANG_CC:-clang-18}"
cxx="${CLANG_CXX:-clang++-18}"
here="$(cd "$(dirname "$0")" && pwd)"
stamp_want="rev=${TOOLCHAIN_REV} cctools=${CCTOOLS_PORT_SHA} ldid=${LDID_SHA256}"
stamp="$prefix/.pt-toolchain-stamp"
mkdir -p "$prefix/bin"

if [ -f "$stamp" ] && [ "$(cat "$stamp")" = "$stamp_want" ] \
   && [ -x "$prefix/bin/arm-apple-darwin11-ld" ]; then
  echo "toolchain cache hit: $prefix"
else
  work="${PT_TOOLCHAIN_WORK:-${RUNNER_TEMP:-${TMPDIR:-/tmp}}/pt-toolchain-build}"
  rm -rf "$work"
  mkdir -p "$work"
  git clone --quiet --depth 1 --branch "$CCTOOLS_PORT_BRANCH" "$CCTOOLS_PORT_REPO" "$work/cctools-port"
  got="$(git -C "$work/cctools-port" rev-parse HEAD)"
  if [ "$got" != "$CCTOOLS_PORT_SHA" ]; then
    echo "cctools-port branch $CCTOOLS_PORT_BRANCH is at $got, expected $CCTOOLS_PORT_SHA" >&2
    exit 1
  fi

  echo "== cctools-port ($CCTOOLS_PORT_BRANCH @ ${CCTOOLS_PORT_SHA:0:12}) with $cc / $cxx"
  cd "$work/cctools-port/cctools"
  # -fblocks: ld64 is written with Clang blocks. xar and TAPI are not needed (SDK 4.3 has real dylibs).
  CC="$cc" CXX="$cxx" ./configure --target=arm-apple-darwin11 --prefix="$prefix" \
      --disable-xar-support --disable-tapi-support \
      CFLAGS="-fblocks" CXXFLAGS="-fblocks"
  make -j"$(nproc)"
  make install
  cd "$work"
fi

echo "== ldid $LDID_VERSION"
ldid_bin="$prefix/bin/ldid"
if [ ! -x "$ldid_bin" ] || ! echo "$LDID_SHA256  $ldid_bin" | sha256sum -c --status - 2>/dev/null; then
  curl -fsSL --retry 3 --retry-delay 5 -o "$ldid_bin" \
      "https://github.com/ProcursusTeam/ldid/releases/download/${LDID_VERSION}/ldid_linux_x86_64"
  echo "$LDID_SHA256  $ldid_bin" | sha256sum -c -
  chmod 0755 "$ldid_bin"
fi

for t in ld otool nm lipo; do
  if [ ! -x "$prefix/bin/arm-apple-darwin11-$t" ]; then
    echo "missing $prefix/bin/arm-apple-darwin11-$t" >&2
    ls -la "$prefix/bin" >&2
    exit 1
  fi
done

# Version lines for the job log (also copied into report.txt).
"$prefix/bin/arm-apple-darwin11-ld" -v 2>&1 | head -3 || true
"$cc" --version | head -1

printf '%s' "$stamp_want" > "$stamp"
echo "toolchain ready: $prefix"
