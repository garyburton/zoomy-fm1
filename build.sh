#!/usr/bin/env bash
# Build Zoomy for the FM-1 (device), the host simulator, or the browser.
#   ./build.sh                 device package: app/build/zoomy.fwsc
#   ./build.sh --host          host simulator:  app/build/host/zoomy_host
#   ./build.sh --web           browser emulator
#   ./build.sh --release 0.1   release package (identity FM-1_42000100)
#   ./build.sh --install       device build (or $FWSC), then install over USB-MIDI
#
# Device builds need the JieLi toolchain + 3 AC79 SDK files, fetched once by
#   base/tools/setup_toolchain.sh     (pinned by hash in base/tools/toolchain.lock)
# and Pillow (base/.venv from `uv sync --frozen` in base/, created by the
# setup script). Linux x86-64 only for the device toolchain.
set -euo pipefail
cd "$(dirname "$0")"
PY=python3
[ -x base/.venv/bin/python ] && PY=base/.venv/bin/python

args=()
install=0
for a in "$@"; do
    if [ "$a" = "--install" ]; then install=1; else args+=("$a"); fi
done

if [ "$install" = 1 ]; then
    fwsc="${FWSC:-app/build/zoomy.fwsc}"
    if [ "${#args[@]}" -eq 0 ] && [ ! -f "$fwsc" ]; then
        "$PY" base/tools/build.py app
    fi
    exec "$PY" base/tools/fm1_install.py "$fwsc"
fi

exec "$PY" base/tools/build.py app "${args[@]}"
