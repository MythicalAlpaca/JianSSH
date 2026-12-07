#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"

# Unified four-platform build entry: Linux, Windows, Android, HarmonyOS.
case "${1:-}" in
  ""|all)
    if [[ $# -gt 0 ]]; then shift; fi
    env -u JIANSSH_PLATFORM zig build "$@"
    env -u JIANSSH_PLATFORM zig build windows "$@"
    ./mobile/android/build.sh
    ./mobile/harmonyos/build.sh
    ;;
  desktop)
    shift
    env -u JIANSSH_PLATFORM zig build "$@"
    env -u JIANSSH_PLATFORM zig build windows "$@"
    ;;
  mobile)
    shift
    ./mobile/android/build.sh "$@"
    ./mobile/harmonyos/build.sh "$@"
    ;;
  linux)
    shift
    exec env -u JIANSSH_PLATFORM zig build "$@"
    ;;
  windows)
    shift
    exec env -u JIANSSH_PLATFORM zig build windows "$@"
    ;;
  android)
    shift
    exec ./mobile/android/build.sh "$@"
    ;;
  harmonyos|ohos)
    shift
    exec ./mobile/harmonyos/build.sh "$@"
    ;;
  deps-check)
    shift
    env -u JIANSSH_PLATFORM zig build deps-check "$@"
    exec env JIANSSH_PLATFORM=windows zig build deps-check "$@"
    ;;
  *)
    # Preserve existing Zig build steps and flags (run, deps-check, etc.).
    exec zig build "$@"
    ;;
esac
