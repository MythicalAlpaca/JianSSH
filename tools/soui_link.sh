#!/usr/bin/env bash
# Sourced by the application and workspace integration builds from the project root.
soui_archives=(render-gdi soui4 utilities4)
soui_flags=(-isystem "$PWD/include/vendor/soui/core" -isystem "$PWD/include/vendor/soui/utilities"
            -isystem "$PWD/include/vendor/soui/$platform")
if [[ $platform == windows ]]; then
  soui_archives=(render-d2d "${soui_archives[@]}")
  soui_flags+=(-DUNICODE -D_UNICODE -DWCHAR_SIZE=2)
  soui_system=(-ld2d1 -ldwrite -lwindowscodecs -lgdiplus -lmsimg32 -lshlwapi -lcomctl32 -loleacc -lusp10)
else
  soui_archives+=(swinx cairo fontconfig freetype png_static pixman-1
                  xkbcommon xcb-imdkit dbus-1 brotlidec brotlicommon expat xcb Xau Xdmcp uuid)
  soui_flags+=(-isystem "$PWD/include/vendor/soui/swinx" -DWCHAR_SIZE=4)
  soui_system=()
fi
soui_libs=()
for name in "${soui_archives[@]}"; do
  soui_libs+=("$PWD/lib/$platform/soui/lib$name.a")
done
