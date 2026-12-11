#!/usr/bin/env bash
# Build the iPhone 3G toolchain into <prefix> (run on Ubuntu 24.04):
#   1. libdispatch + BlocksRuntime from tpoechtrager/apple-libdispatch (pinned commit,
#      CMake + Ninja). Ubuntu 24.04 does not ship libdispatch-dev.
#   2. cctools-port for arm-apple-darwin11 (pinned commit): ld (ld64-957), otool, nm,
#      lipo, ar, ... Linked against (1) with an rpath to <prefix>/lib.
#   3. ldid: ProcursusTeam's prebuilt Linux x86_64 binary, pinned by sha256.
#
# Idempotent: when <prefix>/.pt-toolchain-stamp matches the pins, nothing is rebuilt,
# but the tool binaries and the ldid hash are still verified.
#
# Required environment (pinned in .github/workflows/iphone3g.yml):
#   TOOLCHAIN_REV
#   LIBDISPATCH_REPO  LIBDISPATCH_BRANCH  LIBDISPATCH_SHA
#   CCTOOLS_PORT_REPO CCTOOLS_PORT_BRANCH CCTOOLS_PORT_SHA
#   LDID_VERSION      LDID_SHA256 (lowercase hex)
# Optional: CLANG_CC (default clang-18), CLANG_CXX (default clang++-18).
# Usage: build-toolchain.sh <prefix>
set -euo pipefail

: "${TOOLCHAIN_REV:?}" "${LIBDISPATCH_REPO:?}" "${LIBDISPATCH_BRANCH:?}" "${LIBDISPATCH_SHA:?}"
: "${CCTOOLS_PORT_REPO:?}" "${CCTOOLS_PORT_BRANCH:?}" "${CCTOOLS_PORT_SHA:?}"
: "${LDID_VERSION:?}" "${LDID_SHA256:?}"
prefix="${1:?usage: build-toolchain.sh <prefix>}"
cc="${CLANG_CC:-clang-18}"
cxx="${CLANG_CXX:-clang++-18}"
stamp_want="rev=${TOOLCHAIN_REV} libdispatch=${LIBDISPATCH_SHA} cctools=${CCTOOLS_PORT_SHA} ldid=${LDID_SHA256}"
stamp="$prefix/.pt-toolchain-stamp"
mkdir -p "$prefix/bin"

check_commit() { # <dir> <expected-sha> <what>
  local got
  got="$(git -C "$1" rev-parse HEAD)"
  if [ "$got" != "$2" ]; then
    echo "$3 is at $got, expected $2" >&2
    exit 1
  fi
}

if [ -f "$stamp" ] && [ "$(cat "$stamp")" = "$stamp_want" ] \
   && [ -x "$prefix/bin/arm-apple-darwin11-ld" ] && [ -e "$prefix/lib/libdispatch.so" ]; then
  echo "toolchain cache hit: $prefix"
else
  work="${PT_TOOLCHAIN_WORK:-${RUNNER_TEMP:-${TMPDIR:-/tmp}}/pt-toolchain-build}"
  rm -rf "$work"
  mkdir -p "$work"

  echo "== libdispatch + BlocksRuntime (${LIBDISPATCH_SHA:0:12})"
  git clone --quiet --depth 1 --branch "$LIBDISPATCH_BRANCH" "$LIBDISPATCH_REPO" "$work/apple-libdispatch"
  check_commit "$work/apple-libdispatch" "$LIBDISPATCH_SHA" "apple-libdispatch $LIBDISPATCH_BRANCH"
  cmake -S "$work/apple-libdispatch" -B "$work/libdispatch-build" -G Ninja \
      -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_C_COMPILER="$cc" -DCMAKE_CXX_COMPILER="$cxx" \
      -DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_INSTALL_LIBDIR=lib \
      -DCMAKE_INSTALL_RPATH="$prefix/lib" -DCMAKE_BUILD_WITH_INSTALL_RPATH=ON
  cmake --build "$work/libdispatch-build" --parallel
  cmake --install "$work/libdispatch-build"
  for f in lib/libdispatch.so lib/libBlocksRuntime.so include/dispatch/dispatch.h include/Block.h; do
    if [ ! -e "$prefix/$f" ]; then
      echo "libdispatch install is missing $prefix/$f" >&2
      find "$prefix" -maxdepth 3 | head -50 >&2
      exit 1
    fi
  done

  echo "== cctools-port ($CCTOOLS_PORT_BRANCH @ ${CCTOOLS_PORT_SHA:0:12}) with $cc / $cxx"
  git clone --quiet --depth 1 --branch "$CCTOOLS_PORT_BRANCH" "$CCTOOLS_PORT_REPO" "$work/cctools-port"
  check_commit "$work/cctools-port" "$CCTOOLS_PORT_SHA" "cctools-port $CCTOOLS_PORT_BRANCH"
  cd "$work/cctools-port/cctools"
  # -fblocks: ld64 is written with Clang blocks. xar and TAPI are not needed
  # (the SDK's libraries are real dylibs, not .tbd stubs).
  CC="$cc" CXX="$cxx" ./configure --target=arm-apple-darwin11 --prefix="$prefix" \
      --disable-xar-support --disable-tapi-support \
      CPPFLAGS="-I$prefix/include" \
      CFLAGS="-fblocks" CXXFLAGS="-fblocks" \
      LDFLAGS="-L$prefix/lib -Wl,-rpath,$prefix/lib"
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

# Version lines for the job log (report.txt records them too).
"$prefix/bin/arm-apple-darwin11-ld" -v 2>&1 | head -3 || true
"$cc" --version | head -1

printf '%s' "$stamp_want" > "$stamp"
echo "toolchain ready: $prefix"
