#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
project=$PWD
work=${JIANSSH_DEPS_ROOT:-$project/deps}/soui
mkdir -p "$work"
work=$(cd "$work" && pwd)
source_dir=$work/source
revision=8c0458c5b6d99be0de97a1678425e01e3c5edde0

if [[ ! -d "$source_dir/.git" ]]; then
  git clone --depth 1 --branch 5.3.2.1 https://github.com/soui4/soui.git "$source_dir"
fi
[[ $(git -C "$source_dir" rev-parse HEAD) == "$revision" ]] || { echo 'Unexpected SOUI revision' >&2; exit 1; }
git -C "$source_dir" -c submodule.swinx.url=https://github.com/soui4/swinx.git submodule update --init --depth 1 -- swinx

# Keep Win32 SDK include spelling compatible with the case-sensitive Zig SDK.
zig=$(command -v zig)
zig_lib=$(zig env | python3 -c 'import re,sys; print(re.search(r"\.lib_dir\s*=\s*\"([^\"]+)\"", sys.stdin.read())[1])')
python3 - "$source_dir" "$zig_lib/libc/include/any-windows-any" <<'PY'
from pathlib import Path
import re
import sys

source, sdk = map(Path, sys.argv[1:])
headers = {p.name.lower(): p.name for p in sdk.iterdir() if p.is_file()}
for directory in ('SOUI', 'utilities', 'components/render-gdi', 'components/render-d2d'):
    for path in (source / directory).rglob('*'):
        if path.suffix not in ('.h', '.hpp', '.cpp', '.c'):
            continue
        text = path.read_bytes()
        updated = re.sub(rb'(#\s*include\s*<)([\w.]+)(>)',
                         lambda m: m[1] + headers.get(m[2].decode().lower(), m[2].decode()).encode() + m[3], text)
        if updated != text:
            path.write_bytes(updated)
PY
for patch in soui-no-richedit.patch soui-direct2d.patch; do
  if ! git -C "$source_dir" apply --reverse --check "$project/tools/$patch" 2>/dev/null; then
    git -C "$source_dir" apply "$project/tools/$patch"
  fi
done
if ! git -C "$source_dir" apply --reverse --check "$project/tools/soui-direct2d.patch" 2>/dev/null; then
  git -C "$source_dir" apply "$project/tools/soui-direct2d.patch"
fi

jammy=$work/jammy
mkdir -p "$jammy" "$work/system-include"
fetch() {
  local url=$1 checksum=$2
  local package=$work/${url##*/}
  if [[ ! -f $package ]]; then curl --fail --location --retry 3 "$url" -o "$package"; fi
  printf '%s  %s\n' "$checksum" "$package" | sha256sum -c --status
  dpkg-deb -x "$package" "$jammy"
}
ubuntu=https://archive.ubuntu.com/ubuntu/pool/main
fetch "$ubuntu/libx/libxcb/libxcb1-dev_1.14-3ubuntu3_amd64.deb" ca0c2bb04bd1e21a9087f03b28ff9f3aa8f77eb7294dc5be867bc9336c8bc9cc
fetch "$ubuntu/libx/libxau/libxau-dev_1.0.9-1build5_amd64.deb" 887ee70a06f34e3e59e1df3abf93b801eea9f2d64090273bb1ebc721ff90303d
fetch "$ubuntu/libx/libxdmcp/libxdmcp-dev_1.1.3-0ubuntu5_amd64.deb" bf239d4f40dbfdd96118ed1c2ec0c88b62a9fdbb8211a831f02803f09cf5352d
fetch "$ubuntu/u/util-linux/uuid-dev_2.37.2-4ubuntu3_amd64.deb" f46fd07d4d4593df679d3d1e828a09a8eb00398cdb3de15b588a515bc5e1de49
ln -sfn "$jammy/usr/include/xcb" "$work/system-include/xcb"
ln -sfn "$jammy/usr/include/uuid" "$work/system-include/uuid"
ln -sfn "$project/include/vendor/linux/graphics/X11" "$work/system-include/X11"

vendor=$project/include/vendor/soui
common=(-DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DCMAKE_BUILD_TYPE=Release
        -DSOUI_ENABLE_CORE_LIB=ON -DSOUI_ENABLE_COM_LIB=ON -DSOUI_DISABLE_RICHEDIT=ON
        -DSOUI_BUILD_DEMOS=OFF -DSOUI_BUILD_GAMES=OFF -DSOUI_BUILD_TOOLS=OFF
        -DSOUI_BUILD_HTTPCLIENT=OFF -DSOUI_ENABLE_SVG=OFF -DCMAKE_DISABLE_FIND_PACKAGE_Backtrace=ON)
for platform in linux windows; do
  output=$work/$platform
  mkdir -p "$output"
  cross=()
  render_targets=(render-gdi)
  if [[ $platform == linux ]]; then
    target=x86_64-linux-gnu.2.35
    flags="-isystem $work/system-include"
  else
    target=x86_64-windows-gnu
    flags='-fms-extensions -g0 -fno-addrsig'
    render_targets+=(render-d2d)
    cross=(-DCMAKE_SYSTEM_NAME=Windows -DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY
           -DCMAKE_CXX_COMPILER_ID=GNU -DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON
           -DCMAKE_RC_COMPILER="$zig" '-DCMAKE_RC_COMPILE_OBJECT=<CMAKE_RC_COMPILER> rc /fo <OBJECT> <SOURCE>')
  fi
  for compiler in cc c++; do
    printf '#!/bin/sh\nexec "%s" %s -target %s "$@"\n' "$zig" "$compiler" "$target" > "$output/$compiler"
    chmod +x "$output/$compiler"
  done
  cmake -S "$source_dir" -B "$output/cmake" "${common[@]}" "${cross[@]}" \
    -DCMAKE_C_COMPILER="$output/cc" -DCMAKE_CXX_COMPILER="$output/c++" \
    -DCMAKE_C_FLAGS="$flags" -DCMAKE_CXX_FLAGS="$flags"
  cmake --build "$output/cmake" --target soui4 "${render_targets[@]}" --parallel "${JOBS:-4}"
  source tools/soui_link.sh
  destination=$project/lib/$platform/soui
  mkdir -p "$destination" "$vendor/$platform"
  for library in "${soui_archives[@]}"; do
    archive=lib$library.a
    case $library in
      dbus-1) binary=$output/cmake/lib/$archive ;;
      xcb|Xau|Xdmcp|uuid) binary=$jammy/usr/lib/x86_64-linux-gnu/$archive ;;
      *) binary=$output/cmake/bin/$archive ;;
    esac
    cp "$binary" "$destination/$archive"
  done
  if [[ $platform == linux ]]; then
    ar d "$destination/libxcb-imdkit.a" 8bit_tab_to_h.c.o cjk_tab_to_h.c.o
  fi
  if [[ $platform == windows ]]; then
    # GNU strip renumbers COFF symbols; its LLVM address-significance table
    # would otherwise retain stale symbol indices.
    strip --strip-debug --remove-section=.llvm_addrsig "$destination"/*.a
  else
    strip --strip-debug "$destination"/*.a
  fi
  cp "$output/cmake/config/config.h" "$vendor/$platform/config.h"
  (cd "$project/lib/$platform"; sha256sum ./*.a soui/*.a > SHA256SUMS)
done
mkdir -p "$vendor/core" "$vendor/utilities" "$vendor/swinx"
cp -a "$source_dir/SOUI/include/." "$vendor/core/"
cp -a "$source_dir/utilities/include/." "$vendor/utilities/"
cp -a "$source_dir/swinx/include/." "$vendor/swinx/"
cp -a "$jammy/usr/include/xcb" "$vendor/linux/"
