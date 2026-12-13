#!/usr/bin/env bash
# Builds the small clang + lld that ships with the Linux package, from the official LLVM source. Local only. The Linux
# counterpart of tools/build-game-compiler.ps1. The program needs only glibc, the same baseline as the package.
#
#   tools/build-game-compiler.sh [OUT_DIR] [WORK_DIR]
#
# Writes OUT_DIR/gw2cc and OUT_DIR/include (default: tools/game-compiler/linux-amd64) and does nothing when they are
# already there. WORK_DIR (default: build-game-compiler) gets the source (a download of about 160 MB) and the build tree.
# Needs what tools/package-linux.sh needs (tools/setup-linux-build-env.sh prepares a machine).
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="${1:-$ROOT/tools/game-compiler/linux-amd64}"
WORK="${2:-$ROOT/build-game-compiler}"
OPTIONS="$ROOT/tools/game-compiler.cmake"
LLVM_VERSION=22.1.3
LLVM_SHA256=2488c33a959eafba1c44f253e5bbe7ac958eb53fa626298a3a5f4b87373767cd

fail() { echo "ERROR: $*" >&2; exit 1; }

STAMP="llvm $LLVM_VERSION $LLVM_SHA256 options $(tr -d '\r' < "$OPTIONS" | sha256sum | cut -d' ' -f1)"
if [ -x "$OUT/gw2cc" ] && [ "$(cat "$OUT/stamp.txt" 2>/dev/null)" = "$STAMP" ]; then
  echo "Game compiler is up to date: $OUT/gw2cc"
  exit 0
fi

NAME="llvm-project-$LLVM_VERSION.src"
mkdir -p "$OUT/include" "$WORK"
ARCHIVE="$WORK/$NAME.tar.xz"
if [ ! -f "$ARCHIVE" ]; then
  URL="https://github.com/llvm/llvm-project/releases/download/llvmorg-$LLVM_VERSION/$NAME.tar.xz"
  if command -v curl >/dev/null; then curl -fsSL -o "$ARCHIVE" "$URL"; else wget -q -O "$ARCHIVE" "$URL"; fi
fi
echo "$LLVM_SHA256  $ARCHIVE" | sha256sum -c --status - || fail "$ARCHIVE is not the official LLVM $LLVM_VERSION source"
if [ ! -f "$WORK/src/unpacked.txt" ]; then
  rm -rf "$WORK/src" && mkdir "$WORK/src"
  tar -xJf "$ARCHIVE" -C "$WORK/src" --strip-components=1 --exclude='*/test/*' --exclude='*/unittests/*' \
    "$NAME"/{llvm,clang,lld,cmake,third-party,libunwind,LICENSE.TXT}
  echo "$LLVM_VERSION" > "$WORK/src/unpacked.txt"
fi

cmake -G Ninja -C "$OPTIONS" -S "$WORK/src/llvm" -B "$WORK/linux" \
  -DCMAKE_C_COMPILER=clang-20 -DCMAKE_CXX_COMPILER=clang++-20 -DLLVM_USE_LINKER=lld-20 \
  -DLLVM_ENABLE_PIC=OFF -DLLVM_ENABLE_TERMINFO=OFF -DCMAKE_INSTALL_PREFIX=/gw2cc \
  "-DCMAKE_C_FLAGS=-ffile-prefix-map=$WORK/src=. -ffunction-sections -fdata-sections" \
  "-DCMAKE_CXX_FLAGS=-ffile-prefix-map=$WORK/src=. -ffunction-sections -fdata-sections" \
  "-DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=lld-20 -static-libstdc++ -static-libgcc -Wl,--gc-sections -Wl,--icf=safe"
cmake --build "$WORK/linux" --target llvm-driver
cp "$WORK/linux/bin/llvm" "$OUT/gw2cc"
strip --strip-all "$OUT/gw2cc"
cp "$WORK/src/clang/lib/Headers/"*.h "$OUT/include/"
echo "$STAMP" > "$OUT/stamp.txt"
echo "  $OUT/gw2cc ($(du -h "$OUT/gw2cc" | cut -f1))"
