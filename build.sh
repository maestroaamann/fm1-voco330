#!/usr/bin/env bash
set -euo pipefail

VER=""
if [ "${1:-}" = "--release" ]; then
  VER="${2:-}"
fi

FM1_BASE="${FM1_BASE:-/tmp/fm1-base}"
if [ ! -d "$FM1_BASE" ]; then
  git clone --depth 1 --recurse-submodules https://github.com/charlesvestal/fm1-base.git "$FM1_BASE"
fi

if [[ "$VER" =~ ^[0-9]+\.[0-9]+(\.[0-9]+)?(-[A-Za-z0-9]+)?$ ]]; then
  python3 "$FM1_BASE/tools/build.py" "$PWD" --release "$VER"
  python3 "$FM1_BASE/tools/build.py" "$PWD" --release "$VER" --no-ble
else
  python3 "$FM1_BASE/tools/build.py" "$PWD"
  python3 "$FM1_BASE/tools/build.py" "$PWD" --no-ble
fi
