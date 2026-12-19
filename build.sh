#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")" && pwd)"
NDK="${ANDROID_NDK_HOME:-${ANDROID_NDK_ROOT:-}}"
API="${ANDROID_API:-29}"

if [[ -z "$NDK" ]]; then
  echo "ERROR: set ANDROID_NDK_HOME to your Android NDK path." >&2
  exit 1
fi

HOST_TAG="$(ls "$NDK/toolchains/llvm/prebuilt" | head -n 1)"
CC="$NDK/toolchains/llvm/prebuilt/$HOST_TAG/bin/aarch64-linux-android${API}-clang"
STRIP="$NDK/toolchains/llvm/prebuilt/$HOST_TAG/bin/llvm-strip"

mkdir -p "$ROOT/module/bin" "$ROOT/module/zygisk" "$ROOT/dist"

XZ="$ROOT/third_party/xz-embedded"
XZ_SRCS=(
  "$XZ/xz_crc32.c"
  "$XZ/xz_crc64.c"
  "$XZ/xz_dec_lzma2.c"
  "$XZ/xz_dec_stream.c"
)

echo "Building resolve_flutter (arm64-v8a)..."
"$CC" -Os -Wall -Wextra -Wno-unused-parameter -fPIE -pie \
  -DXZ_DEC_ANY_CHECK -DXZ_USE_CRC64 \
  -I "$XZ" -I "$ROOT/src" \
  "$ROOT/src/resolve_flutter.c" "${XZ_SRCS[@]}" \
  -o "$ROOT/module/bin/resolve_flutter"
"$STRIP" --strip-all "$ROOT/module/bin/resolve_flutter"

echo "Building zygisk/arm64-v8a.so..."
"$CC" -shared -fPIC -O2 -nostdlib -ffreestanding -fno-stack-protector -fvisibility=hidden \
  -I "$ROOT/src/freestanding" -I "$ROOT/src" \
  "$ROOT/src/hyper_no_halo.c" \
  -lc -ldl -llog \
  -Wl,--version-script="$ROOT/src/exports.map" -Wl,-z,max-page-size=16384 -Wl,--no-undefined \
  -o "$ROOT/module/zygisk/arm64-v8a.so"
"$STRIP" --strip-unneeded "$ROOT/module/zygisk/arm64-v8a.so"

VERSION="$(grep '^version=' "$ROOT/module/module.prop" | cut -d= -f2)"
OUT_ZIP="$ROOT/dist/HyperNoHalo-${VERSION}.zip"
rm -f "$OUT_ZIP"
(cd "$ROOT/module" && zip -r9 "$OUT_ZIP" . -x "cache/*")
echo "Packaged: $OUT_ZIP"
