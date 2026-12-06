# Zoomy FM-1

A custom firmware for the **M-VAVE FM-1** pocket synth: a port of
[**Zoomy**](../zoomy) — the web recreation of the **Zoom RhythmTrak
RT-223** drum machine — to the FM-1's hardware, built on
[**fm1-base**](https://github.com/charlesvestal/fm1-base)
(`base/`, a git submodule on felucca-bsp).

10 voices (kick, snare, hats, toms, crash, ride, extra) — synthesized
by default, or sampled from your own Zoomy pack — a 16-step sequencer
with Zoomy's Rock/Funk/Electro starter patterns, randomize, tap
tempo, swing, per-voice sound shaping (TWEAK mode), velocity-sensitive
pad playing from the piano keys,
and an amber RT‑223-style screen.

![screenshot](docs/img/screen-main.png)

> **Status:** builds and passes all host tests (core unit test +
> fm1-base host simulator), and produces a device package
> (`zoomy.fwsc`). **It has not been flashed to a real FM-1 yet.**
> Before installing: back up the whole flash with M-Flasher and read
> the recovery notes in [docs/RESEARCH.md](docs/RESEARCH.md) §5.
> Synth by default; load your Zoomy
> sample pack with `tools/pack_samples.py` + the site's companion
> page (or the emulator's Load samples… button) for the 70 sampled
> factory kits (see the manual).

## Build & test

```bash
git submodule update --init --recursive        # base/ = fm1-base (+ felucca-bsp)
base/tools/setup_toolchain.sh                  # once: JieLi toolchain + SDK files
                                               # (Linux x86-64; ~450 MB, kept local)
./build.sh                                     # device: app/build/zoomy.fwsc
./build.sh --host                              # host simulator
./build.sh --web                               # browser emulator (needs Emscripten on PATH)
tests/run_tests.sh                             # core test + host-sim script, no hardware
./build.sh --install                           # flash app/build/zoomy.fwsc over USB-MIDI
```

The pattern data is generated from the web app:
`python3 tools/gen_patterns.py` rewrites `app/zoomy_presets.h` from
`../zoomy/src/lib/patterns.ts` (run it after editing presets there;
`tests/run_tests.sh` checks the committed header is fresh). Kit
names are generated the same way (`tools/gen_kits.py`), and sample
bundles are packed with `tools/pack_samples.py` (see the manual).

## Controls (quick version)

**PLAY** run/stop · **SEQ** LIVE→GRID→TWEAK (sound shaping) · keys play pads (LIVE) or toggle
steps (GRID) · **SELECT** tempo · **ALGO** pattern · **PRESET** kit ·
**K1** voice · **K2** swing · **K3/K4** rotate · **EDIT** random ·
**GLO** clear · **HOME** tap tempo · **SAVE** store · MASTER volume.
Full manual: [app/docs/MANUAL.md](app/docs/MANUAL.md).

## Layout

```
app/            the firmware (fm1-base app contract)
  app.c/app.h   platform glue: input, screen, storage, MIDI
  zoomy_core.*  pure-C DSP + sequencer (host-testable, no platform deps)
  zoomy_presets.h  generated starter patterns (tools/gen_patterns.py)
  zoomy_kits.h     generated factory-kit names (tools/gen_kits.py)
  web/emu/app.js   emulator page part (Load samples… button)
  tests/        host-simulator script (basic.txt)
base/           fm1-base submodule (felucca-bsp inside it)
docs/           RESEARCH.md (FM-1 + ecosystem), PORTING.md (web→FM-1 map)
tests/          test_core.c (unit), run_tests.sh (everything)
tools/          gen_patterns.py, gen_kits.py, pack_samples.py
build.sh        device / host / web / release / install wrapper
```

## Credits & licence

MPL-2.0 (app files SPDX-marked). Built on fm1-base and felucca-bsp
(MPL-2.0). The musical content (patterns, voice recipes) is ported
from the Zoomy web recreation of the Zoom RT-223; the RT-223 is a
discontinued Zoom product and this is an unofficial homage —
no Zoom samples are included or distributed (they never were: the
web app's RT-234 proxy samples stay local-only there too).

Research background: [docs/RESEARCH.md](docs/RESEARCH.md) — hardware,
the Felucca/fm1-base/FM1 Open ecosystem, how `.fwsc` packages are
built and installed, and the recovery ladder.
