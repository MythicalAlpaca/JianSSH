#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
ROOT="$(cd ../.. && pwd)"
TOOLS="$HOME/.local/share/jianssh-android-tools"
if [[ -z "${JAVA_HOME:-}" && -x "$TOOLS/jdk/bin/java" ]]; then export JAVA_HOME="$TOOLS/jdk"; fi
if [[ -n "${JAVA_HOME:-}" ]]; then export PATH="$JAVA_HOME/bin:$PATH"; fi
if [[ -z "${ANDROID_HOME:-}" && -d "$TOOLS/sdk" ]]; then export ANDROID_HOME="$TOOLS/sdk"; fi
export ANDROID_SDK_ROOT="${ANDROID_SDK_ROOT:-${ANDROID_HOME:-}}"
if ! command -v java >/dev/null; then echo '需要 JDK 17，请设置 JAVA_HOME' >&2; exit 1; fi
if [[ -z "$ANDROID_SDK_ROOT" && ! -f local.properties ]]; then echo '需要 Android SDK 35，请设置 ANDROID_HOME 或 local.properties' >&2; exit 1; fi

python3 "$ROOT/tools/generate_version.py" --header "$ROOT/build/generated/jianssh_version.h"
python3 "$ROOT/tools/embed_assets.py"
bash "$ROOT/tools/build_mobile_deps.sh" --android

if [[ $# -eq 0 ]]; then set -- assembleDebug; fi
if [[ -x "$TOOLS/gradle-8.9/bin/gradle" ]]; then exec "$TOOLS/gradle-8.9/bin/gradle" --no-daemon --max-workers=2 "$@"; fi
exec ./gradlew --no-daemon --max-workers=2 "$@"
