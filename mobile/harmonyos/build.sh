#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
ROOT="$(cd ../.. && pwd)"
TOOLS="${HARMONYOS_TOOLS:-$HOME/harmonyos-tools-6.0.1.251/command-line-tools}"
if [[ -z "${JAVA_HOME:-}" && -x "$HOME/.local/share/jianssh-android-tools/jdk/bin/java" ]]; then
  export JAVA_HOME="$HOME/.local/share/jianssh-android-tools/jdk"
fi
if [[ -n "${JAVA_HOME:-}" ]]; then export PATH="$JAVA_HOME/bin:$PATH"; fi
if [[ -d "$TOOLS/tool/node/bin" ]]; then export PATH="$TOOLS/tool/node/bin:$PATH"; fi
if [[ -d "$TOOLS/bin" ]]; then export PATH="$TOOLS/bin:$PATH"; fi
if ! command -v hvigorw >/dev/null; then
  echo "未找到 hvigorw，请设置 HARMONYOS_TOOLS 或 PATH。" >&2
  exit 1
fi

python3 "$ROOT/tools/generate_version.py" --header "$ROOT/build/generated/jianssh_version.h"
python3 "$ROOT/tools/embed_assets.py"
bash "$ROOT/tools/build_mobile_deps.sh" --harmonyos

if [[ ! -d oh_modules ]]; then
  ohpm install --all
fi
if [[ $# -eq 0 ]]; then
  set -- assembleHap --mode module -p product=default -p buildMode=debug --no-daemon
fi
exec hvigorw "$@"
