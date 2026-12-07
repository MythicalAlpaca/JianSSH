#!/usr/bin/env bash
# Cross-compile static core (zlib, mbedTLS, libssh2, libvterm, SQLite) and
# SOUI 5.3.2.1 (render-gdi, soui4, utilities4, swinx/mobile, cairo, freetype,
# fontconfig, pixman, libpng, expat, brotli) dependencies for Android or HarmonyOS arm64.
set -euo pipefail

PROJECT_ROOT=$(cd "$(dirname "$0")/.." && pwd)
CACHE_ROOT="${JIANSSH_MOBILE_DEPS_DIR:-$HOME/.cache/jianssh-mobile-deps}"
PLATFORM=""
JOBS="${JOBS:-$(nproc 2>/dev/null || echo 4)}"

while (($#)); do
  case "$1" in
    --android) PLATFORM=android; shift;;
    --harmonyos|--ohos) PLATFORM=harmonyos; shift;;
    --jobs|-j) JOBS="${2:?}"; shift 2;;
    --help|-h) echo "Usage: $0 <--android|--harmonyos> [--jobs N]"; exit 0;;
    *) echo "Unknown argument: $1" >&2; exit 2;;
  esac
done

if [[ -z "$PLATFORM" ]]; then
  echo "Specify --android or --harmonyos" >&2
  exit 2
fi

SRC_DIR="$CACHE_ROOT/sources"
PREFIX="$CACHE_ROOT/${PLATFORM}-arm64"
WORK="$CACHE_ROOT/work-${PLATFORM}-arm64"
mkdir -p "$SRC_DIR" "$PREFIX/include" "$PREFIX/include/libvterm" "$PREFIX/include/sqlite" "$PREFIX/include/soui" "$PREFIX/lib" "$PREFIX/lib/soui" "$WORK"

# 1. Resolve toolchain
if [[ "$PLATFORM" == "harmonyos" ]]; then
  OHOS_TOOLS="${HARMONYOS_TOOLS:-$HOME/harmonyos-tools-6.0.1.251/command-line-tools}"
  OHOS_SDK="$OHOS_TOOLS/sdk/default/openharmony"
  TOOLCHAIN="$OHOS_SDK/native/build/cmake/ohos.toolchain.cmake"
  CMAKE_BIN="$OHOS_SDK/native/build-tools/cmake/bin/cmake"
  CC_BIN="$OHOS_SDK/native/llvm/bin/clang"
  AR_BIN="$OHOS_SDK/native/llvm/bin/llvm-ar"
  SYSROOT="$OHOS_SDK/native/sysroot"
  [[ -f "$TOOLCHAIN" ]] || { echo "Missing HarmonyOS toolchain: $TOOLCHAIN" >&2; exit 1; }
  TARGET_FLAGS=(--target=aarch64-linux-ohos --sysroot="$SYSROOT")
  CMAKE_TC_ARGS=(-DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN" -DOHOS_ARCH=arm64-v8a)
else
  ANDROID_HOME="${ANDROID_HOME:-$HOME/.local/share/jianssh-android-tools/sdk}"
  NDK_DIR="${ANDROID_NDK_HOME:-}"
  if [[ -z "$NDK_DIR" ]]; then
    NDK_DIR=$(ls -d "$ANDROID_HOME"/ndk/* 2>/dev/null | sort -V | tail -n 1 || true)
  fi
  [[ -d "$NDK_DIR" ]] || { echo "Missing Android NDK under $ANDROID_HOME/ndk" >&2; exit 1; }
  TOOLCHAIN="$NDK_DIR/build/cmake/android.toolchain.cmake"
  CMAKE_BIN=$(ls -d "$ANDROID_HOME"/cmake/*/bin/cmake 2>/dev/null | sort -V | tail -n 1 || command -v cmake)
  CC_BIN="$NDK_DIR/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android28-clang"
  AR_BIN="$NDK_DIR/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-ar"
  TARGET_FLAGS=()
  CMAKE_TC_ARGS=(-DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN" -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-28 -DANDROID_STL=c++_static)
fi

if [[ -f "$PREFIX/.done" ]]; then
  echo "Mobile deps already built: $PREFIX"
  exit 0
fi

# 2. Fetch and verify pinned core source archives
python3 - "$SRC_DIR" <<'PY'
import hashlib, pathlib, subprocess, sys
src = pathlib.Path(sys.argv[1])
items = [
  ('zlib-1.3.1.tar.gz', 'https://zlib.net/fossils/zlib-1.3.1.tar.gz', '9a93b2b7dfdac77ceba5a558a580e74667dd6fede4585b91eefb60f03b72df23'),
  ('mbedtls-3.6.4.tar.bz2', 'https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-3.6.4/mbedtls-3.6.4.tar.bz2', 'ec35b18a6c593cf98c3e30db8b98ff93e8940a8c4e690e66b41dfc011d678110'),
  ('libssh2-1.11.1.tar.gz', 'https://libssh2.org/download/libssh2-1.11.1.tar.gz', 'd9ec76cbe34db98eec3539fe2c899d26b0c837cb3eb466a56b0f109cabf658f7'),
  ('libvterm-0.3.3.tar.gz', 'https://www.leonerd.org.uk/code/libvterm/libvterm-0.3.3.tar.gz', '09156f43dd2128bd347cbeebe50d9a571d32c64e0cf18d211197946aff7226e0'),
  ('sqlite-amalgamation-3470200.zip', 'https://www.sqlite.org/2024/sqlite-amalgamation-3470200.zip', 'aa73d8748095808471deaa8e6f34aa700e37f2f787f4425744f53fdd15a89c40'),
]
for name, url, expected in items:
  p = src / name
  if not p.exists() or hashlib.sha256(p.read_bytes()).hexdigest() != expected:
    subprocess.run(['curl', '-fsSL', '--retry', '5', '--retry-all-errors', url, '-o', str(p)], check=True)
  actual = hashlib.sha256(p.read_bytes()).hexdigest()
  if actual != expected:
    raise SystemExit(f'SHA256 mismatch: {p}: {actual}')
  print(f'SHA256 OK {name}', flush=True)
PY

# Extract core archives into work dir
python3 - "$SRC_DIR" "$WORK" <<'PY'
import pathlib, sys, tarfile, zipfile
src, work = map(pathlib.Path, sys.argv[1:])
for name, check in [
  ('zlib-1.3.1.tar.gz', 'zlib-1.3.1'),
  ('mbedtls-3.6.4.tar.bz2', 'mbedtls-3.6.4'),
  ('libssh2-1.11.1.tar.gz', 'libssh2-1.11.1'),
  ('libvterm-0.3.3.tar.gz', 'libvterm-0.3.3'),
  ('sqlite-amalgamation-3470200.zip', 'sqlite-amalgamation-3470200'),
]:
  if (work / check).exists():
    continue
  p = src / name
  if p.suffix == '.zip':
    with zipfile.ZipFile(p) as z: z.extractall(work)
  else:
    with tarfile.open(p) as t: t.extractall(work, filter='data')
PY

COMMON_CMAKE=("${CMAKE_TC_ARGS[@]}"
  -DCMAKE_BUILD_TYPE=Release
  -DCMAKE_INSTALL_PREFIX="$PREFIX"
  -DCMAKE_INSTALL_LIBDIR=lib
  -DCMAKE_POSITION_INDEPENDENT_CODE=ON
  -DBUILD_SHARED_LIBS=OFF
  -DCMAKE_POLICY_VERSION_MINIMUM=3.5
  -DCMAKE_C_FLAGS="-Wno-error=unused-command-line-argument"
  -DCMAKE_CXX_FLAGS="-Wno-error=unused-command-line-argument")

# 3. Build zlib
if [[ ! -f "$PREFIX/lib/libz.a" ]]; then
  "$CMAKE_BIN" -S "$WORK/zlib-1.3.1" -B "$WORK/b-zlib" "${COMMON_CMAKE[@]}" -DZLIB_BUILD_EXAMPLES=OFF
  "$CMAKE_BIN" --build "$WORK/b-zlib" --target zlibstatic -j "$JOBS"
  if [[ -f "$WORK/b-zlib/libz.a" ]]; then cp "$WORK/b-zlib/libz.a" "$PREFIX/lib/"; else cp "$WORK/b-zlib/libzlibstatic.a" "$PREFIX/lib/libz.a"; fi
  cp "$WORK/zlib-1.3.1/zlib.h" "$WORK/b-zlib/zconf.h" "$PREFIX/include/"
fi

# 4. Build mbedTLS 3.6.4
if [[ ! -f "$PREFIX/lib/libmbedcrypto.a" ]]; then
  "$CMAKE_BIN" -S "$WORK/mbedtls-3.6.4" -B "$WORK/b-mbedtls" "${COMMON_CMAKE[@]}" \
    -DENABLE_PROGRAMS=OFF -DENABLE_TESTING=OFF \
    -DUSE_SHARED_MBEDTLS_LIBRARY=OFF -DUSE_STATIC_MBEDTLS_LIBRARY=ON
  "$CMAKE_BIN" --build "$WORK/b-mbedtls" -j "$JOBS"
  "$CMAKE_BIN" --install "$WORK/b-mbedtls"
fi

# 5. Build libssh2 1.11.1
if [[ ! -f "$PREFIX/lib/libssh2.a" ]]; then
  "$CMAKE_BIN" -S "$WORK/libssh2-1.11.1" -B "$WORK/b-libssh2" "${COMMON_CMAKE[@]}" \
    -DBUILD_STATIC_LIBS=ON -DBUILD_EXAMPLES=OFF -DBUILD_TESTING=OFF \
    -DCRYPTO_BACKEND=mbedTLS \
    -DMBEDTLS_INCLUDE_DIR="$PREFIX/include" \
    -DMBEDCRYPTO_LIBRARY="$PREFIX/lib/libmbedcrypto.a" \
    -DENABLE_ZLIB_COMPRESSION=ON \
    -DZLIB_INCLUDE_DIR="$PREFIX/include" \
    -DZLIB_LIBRARY="$PREFIX/lib/libz.a"
  "$CMAKE_BIN" --build "$WORK/b-libssh2" -j "$JOBS"
  "$CMAKE_BIN" --install "$WORK/b-libssh2"
fi

# 6. Build libvterm 0.3.3 & SQLite 3.47.2
if [[ ! -f "$PREFIX/lib/libvterm.a" ]]; then
  mkdir -p "$WORK/obj-vterm"
  for s in "$WORK/libvterm-0.3.3"/src/*.c; do
    "$CC_BIN" "${TARGET_FLAGS[@]}" -O2 -fPIC -std=c99 -I"$WORK/libvterm-0.3.3/include" -c "$s" -o "$WORK/obj-vterm/$(basename "$s" .c).o"
  done
  "$AR_BIN" rcs "$PREFIX/lib/libvterm.a" "$WORK"/obj-vterm/*.o
  cp "$WORK/libvterm-0.3.3"/include/*.h "$PREFIX/include/"
  cp "$WORK/libvterm-0.3.3"/include/*.h "$PREFIX/include/libvterm/"
fi

if [[ ! -f "$PREFIX/lib/libsqlite3.a" ]]; then
  mkdir -p "$WORK/obj-sqlite"
  "$CC_BIN" "${TARGET_FLAGS[@]}" -O2 -fPIC -DSQLITE_THREADSAFE=1 -c "$WORK/sqlite-amalgamation-3470200/sqlite3.c" -o "$WORK/obj-sqlite/sqlite3.o"
  "$AR_BIN" rcs "$PREFIX/lib/libsqlite3.a" "$WORK/obj-sqlite/sqlite3.o"
  cp "$WORK/sqlite-amalgamation-3470200/sqlite3.h" "$WORK/sqlite-amalgamation-3470200/sqlite3ext.h" "$PREFIX/include/"
  cp "$WORK/sqlite-amalgamation-3470200/sqlite3.h" "$WORK/sqlite-amalgamation-3470200/sqlite3ext.h" "$PREFIX/include/sqlite/"
fi

# 7. Prepare SOUI 5.3.2.1 source
SOUI_SRC="${JIANSSH_SOUI_SRC:-}"
if [[ -z "$SOUI_SRC" ]]; then
  if [[ -d /tmp/opencode/jianssh-soui/SOUI ]]; then
    SOUI_SRC=/tmp/opencode/jianssh-soui
  else
    SOUI_SRC="$SRC_DIR/soui-5.3.2.1"
    if [[ ! -d "$SOUI_SRC/.git" ]]; then
      git clone --depth 1 --branch 5.3.2.1 https://github.com/soui4/soui.git "$SOUI_SRC"
      git -C "$SOUI_SRC" -c submodule.swinx.url=https://github.com/soui4/swinx.git submodule update --init --depth 1 -- swinx
      git -C "$SOUI_SRC" apply "$PROJECT_ROOT/tools/soui-no-richedit.patch" || true
    fi
  fi
fi

# 8. Build SOUI static archives (render-gdi, soui4, utilities4, swinx + cairo/freetype/fontconfig/pixman/libpng/expat/brotli)
if [[ ! -f "$PREFIX/lib/soui/libsoui4.a" || ! -f "$PREFIX/lib/soui/librender-gdi.a" ]]; then
  "$CMAKE_BIN" -S "$SOUI_SRC" -B "$WORK/b-soui" "${CMAKE_TC_ARGS[@]}" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
    -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
    -DTOOLCHAIN_SUPPORTS_ATTRIBUTE_CONSTRUCTOR_EXITCODE=0 \
    -DTOOLCHAIN_SUPPORTS_ATTRIBUTE_CONSTRUCTOR_EXITCODE__TRYRUN_OUTPUT="" \
    -DTOOLCHAIN_SUPPORTS_ATTRIBUTE_DESTRUCTOR_EXITCODE=0 \
    -DTOOLCHAIN_SUPPORTS_ATTRIBUTE_DESTRUCTOR_EXITCODE__TRYRUN_OUTPUT="" \
    -DSOUI_ENABLE_CORE_LIB=ON \
    -DSOUI_ENABLE_COM_LIB=ON \
    -DSOUI_DISABLE_RICHEDIT=ON \
    -DSOUI_BUILD_RICHEDIT=OFF \
    -DSOUI_BUILD_WS=OFF \
    -DSOUI_BUILD_DEMOS=OFF \
    -DSOUI_BUILD_GAMES=OFF \
    -DSOUI_BUILD_TOOLS=OFF \
    -DSOUI_BUILD_HTTPCLIENT=OFF \
    -DSOUI_ENABLE_SVG=OFF \
    -DSOUI_ENABLE_ACC=OFF \
    -DCMAKE_DISABLE_FIND_PACKAGE_Backtrace=ON \
    -DCMAKE_C_FLAGS="-fPIC -Wno-error=unused-command-line-argument" \
    -DCMAKE_CXX_FLAGS="-fPIC -Wno-error=unused-command-line-argument -Wno-inconsistent-missing-override -I$SOUI_SRC/soui-ohos-lib/src/main/cpp -I$SOUI_SRC/soui-ohos-lib/src/main/cpp/include -I$SOUI_SRC/soui-android-lib/src/main/cpp/include"
  "$CMAKE_BIN" --build "$WORK/b-soui" --target soui4 render-gdi -j "$JOBS"

  for lib in render-gdi soui4 utilities4 swinx cairo fontconfig freetype png_static pixman-1 brotlidec brotlicommon expat; do
    found=$(find "$WORK/b-soui" -name "lib${lib}.a" | head -n 1 || true)
    if [[ -n "$found" ]]; then
      cp "$found" "$PREFIX/lib/soui/lib${lib}.a"
    else
      echo "ERROR: Missing built SOUI archive lib${lib}.a" >&2
      exit 1
    fi
  done
  cp "$WORK/b-soui/config/config.h" "$PREFIX/include/soui/config.h"
fi

touch "$PREFIX/.done"
echo "MOBILE_DEPS_OK platform=$PLATFORM prefix=$PREFIX"
