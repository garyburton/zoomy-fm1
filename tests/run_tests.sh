#!/usr/bin/env bash
# All Zoomy tests that need no FM-1 hardware:
#   1. the pattern generator reproduces the committed header from
#      ../zoomy's presets (tools/gen_patterns.py);
#   2. the pure-C core unit test (tests/test_core.c, host libm),
#      including sample-bundle playback (synthetic pack, packed live);
#   3. the fm1-base host simulator script (app/tests/basic.txt).
# Run from anywhere: tests/run_tests.sh
set -euo pipefail
cd "$(dirname "$0")/.."
PY=python3
[ -x base/.venv/bin/python ] && PY=base/.venv/bin/python
TMP="$(mktemp -d)"; trap 'rm -rf "$TMP"' EXIT

before="$(sha256sum app/zoomy_presets.h | cut -d' ' -f1)"
"$PY" tools/gen_patterns.py
after="$(sha256sum app/zoomy_presets.h | cut -d' ' -f1)"
[ "$before" = "$after" ] || { echo "FAIL: app/zoomy_presets.h is stale (../zoomy presets changed?)"; exit 1; }
echo "ok: generated presets match ../zoomy"

# generated kit names must be fresh, like the presets
before="$(sha256sum app/zoomy_kits.h | cut -d' ' -f1)"
"$PY" tools/gen_kits.py >/dev/null
after="$(sha256sum app/zoomy_kits.h | cut -d' ' -f1)"
[ "$before" = "$after" ] || { echo "FAIL: app/zoomy_kits.h is stale (../zoomy kit list changed?)"; exit 1; }
echo "ok: generated kit names match ../zoomy"

# synthetic sample pool -> pack -> verify -> play through the core
"$PY" tests/synthetic_pack.py "$TMP/synth.zip"
"$PY" tools/pack_samples.py "$TMP/synth.zip" "$TMP/synth.bin" >/dev/null
"$PY" tools/pack_samples.py --verify "$TMP/synth.bin"

cc -O2 -ffp-contract=off -Wall -Wextra -DZOOMY_CORE_LIBM -Iapp \
   tests/test_core.c app/zoomy_core.c -o "$TMP/test_core" -lm
"$TMP/test_core" "$TMP/synth.bin"

"$PY" base/tools/build.py app --host >/dev/null
app/build/host/zoomy_host app/tests/basic.txt app/build/host
echo "ALL TESTS PASSED"
