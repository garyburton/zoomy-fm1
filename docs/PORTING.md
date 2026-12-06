# Porting Zoomy (web) → Zoomy FM-1

Zoomy (`../zoomy`) is a Next.js/Tone.js recreation of the Zoom
RhythmTrak RT-223. This firmware is a ground-up C port of its musical
content — not a transliteration of TypeScript. What carries over, what
changes shape, and what is deliberately deferred:

## Voice mapping (Tone.js → C DSP, in `app/zoomy_core.c`)

| Voice (pad) | Web (tone-engine.ts) | FM-1 synth voices (default) |
|---|---|---|
| Kick (0) | MembraneSynth C1, pitchDecay .03, 6 oct | sine, pitch glide 120→47 Hz ~30 ms, exp decay τ≈110 ms |
| Tom 1 (1) | MembraneSynth D2 | sine 82→73 Hz, τ≈90 ms |
| Snare (2) | NoiseSynth → 1800 Hz bandpass | HP+LP noise (~3.4–5 kHz band) + 190 Hz body sine |
| Tom 2 (3) | MembraneSynth B1 | sine 69→62 Hz, τ≈100 ms |
| Closed hat (4) | NoiseSynth → 7500 Hz HP (MetalSynth avoided: cost) | HP noise (one-pole ~5.7 kHz), τ≈18 ms; **chokes open hat** (3 ms fade) |
| Tom 3 (5) | MembraneSynth G1 | sine 58→49 Hz, τ≈120 ms |
| Open hat (6) | same, longer env | HP noise (~5.7 kHz), τ≈90 ms |
| Crash (7) | MetalSynth (6 FM osc) | bright HP noise + HF square partials 3190/4710 Hz (cheap stand-in; the original 517/743 Hz partials read as a low pitched tone) |
| Extra 1 (8) | square blip A5 (placeholder) | square 880 Hz, τ≈40 ms (same placeholder) |
| Ride (9) | FMSynth bell, harmonicity 8, idx 12 | 2-op FM, carrier 980 Hz, mod 5.94×, index 18→3 with env, + HP stick noise |

Tone ADSR stages become one exponential τ per voice. Gains follow the
web per-voice dB volumes with headroom; the mix clamps at ±1.

## Sequencer, patterns, kits

- **Pattern**: 10 voices × 16 steps as `uint16_t` masks — the web
  app's `Record<VoiceId, boolean[16]>` flattened. Starter presets
  (Rock 112 BPM, Funk 98, Electro 126) are **generated** from
  `../zoomy/src/lib/patterns.ts` by `tools/gen_patterns.py` into
  `app/zoomy_presets.h`; the core test round-trips them to the exact
  web strings.
- **Randomize**: zoomy's `randomPattern()` rules ported (snare anchors
  on steps 5/13, sparse kick, 8th-note hats, tom fill, crash on 1),
  with an xorshift32 RNG instead of `Math.random` — same musical
  rules, not hit-for-hit identical patterns.
- **Tempo**: 40–250 BPM (RT-223 range), 16ths; duration from the
  actual crystal rate (44,117.65 Hz). Swing (0–50%) extends even
  16ths/shortens odd, bar length unchanged. Tap tempo on HOME.
- **Kits:** 4 synth variations by default (Studio/Rock/Electro/Jazz:
  decay ×, pitch ×, hat brightness, snare gain). **Sampled kits
  (done):** `tools/pack_samples.py` replicates the web app's
  `buildSourceKits` + `factoryKitFiles` exactly (RT-234 A/B +
  MRT-3B Kit1..20 rotation, Jazz/Voice-Percussion synth fallbacks,
  clap substitution), then encodes the 135 unique assigned samples
  of the Frankenstein pack — mono, trimmed at -50 dB, kick/toms at
  11 kHz and the rest at 22 kHz, per-voice duration caps, IMA-style
  ADPCM, crash/open-hat/ride tails separately coded for looping —
  into a 277,563-byte ZYS2 bundle (budget 278,528). Upload it to
  the FM-1's companion **samples** file (site companion page or
  `fm1_companion.py put`); it is stored at flash 0x97000/0x98000,
  header committed last after a read-back CRC. PRESET then cycles
  00 BASIC ... 69 SFX 2 after the synth kits; voices without a
  sample assignment keep their synth recipe. The bundle is user
  data: pack locally, never commit it (the RT-234 licence forbids
  redistribution, same as in the web repo).

## UI mapping (web → FM-1 panel, see `app/app.c` header)

| Web control | FM-1 |
|---|---|
| PLAY/STOP buttons | **PLAY** button |
| Step grid (click steps) | **GRID mode**: white keys toggle steps 1–16 of the selected voice; the 10×16 grid is drawn on the 240×240 screen (the web grid, shrunk) |
| Pads 0–9 / keyboard 0–9 | **LIVE mode**: first 10 piano keys audition voices by pad number, velocity from `APP_TOUCH` (the RT‑223 pads are velocity-sensitive) |
| +/− tempo, tap TEMPO | **SELECT** encoder (BPM), **HOME** button (tap) |
| Pattern selector | **ALGO** encoder cycles Rock/Funk/Electro; editing makes it CUSTOM |
| SOUND KIT selector | **PRESET** encoder cycles synth kits, then sampled factory kits 00–69 (when a bundle is loaded) |
| FUNCTION (randomize) | **EDIT** button |
| BANK (prev/next pattern) | ALGO encoder (web already adapted BANK; FM‑1 has a real pattern cycler) |
| — (no web equivalent) | **K1** selected voice, **K2** swing, **K3** rotate voice, **K4** rotate pattern, **GLO** clear, **SEQ** LIVE↔GRID, **SAVE** stores pattern+settings (lit while unsaved) |
| LCD (amber) | fm1-base canvas UI on an amber backlit ground (`LCD_BG`, black text): BPM big, beat, pattern name, kit/swing/voice footer — the RT-223's amber LCD look |

Unassigned buttons (FX, SEL, ENV, LFO, ARP, REC, OCT±) only announce
themselves — no fake controls. REC-at-power-on stays the platform
update key. Encoders are turn-only on this hardware, hence turn-based
functions (no encoder "push" exists to map).

## Storage & MIDI

- Settings record (magic `ZM01`): BPM, swing, kit index (0–3 synth, 4–73 sampled), preset index,
  selected voice, mode, and the pattern masks. Saved with SAVE
  (and downloadable via the companion service as a file). Wrong
  magic/range → defaults (Rock starter).
- MIDI in: GM drum-map subset (36 kick, 38 snare, 42/46 hats, 45/48/50
  toms, 49 crash, 51 ride, 39 extra) plus chromatic F3… pad playing.
  MIDI out: pad hits send the GM note. Sequencer MIDI-out and MIDI
  clock sync are phase 2.

## Sound shaping (TWEAK mode)

- **Modes:** SEQ cycles LIVE → GRID → TWEAK. TWEAK shows the selected
  voice's parameters four to a page, labelled by encoder
  (SELECT/ALGO/PRESET/K1); K2 pages, K3 selects voice, K4 cycles kit;
  piano keys audition as in LIVE and a stopped-sequencer param turn
  previews the voice.
- **Param sets** (in `zoomy_core.c`): synth voices differ per voice —
  kick LEVEL/PITCH/DECAY/CLICK, toms LEVEL/PITCH/DECAY/TONE (glide),
  snare LEVEL/DECAY/PITCH/SNAP/BODY/BRIGHT, hats LEVEL/DECAY/BRIGHT,
  crash LEVEL/DECAY/BRIGHT/METAL, ride LEVEL/DECAY/PING/STICK,
  extra LEVEL/PITCH/DECAY/WAVE. Sampled voices: LEVEL/PITCH (±12 st)/
  ENV (gate decay)/TONE (lowpass). **Slot indices are load-bearing** —
  trigger/tick code reads them by position.
- **Persistence:** settings magic `ZM02` stores both param arrays
  per voice beside the pattern; a `ZM01` record loads defaults.
- **Display:** amber LCD palette (`LCD_BG`/`LCD_CARD`/`LCD_INK`/
  `LCD_DIM`/`LCD_CELL` in `app.c`) — black text on amber throughout.

## Milestones

- [x] **M1** Research + repo: `base/` = fm1-base submodule, `app/` on
  the template contract, pure-C core + host unit test,
  host-simulator script, screen in amber RT‑223 style.
- [x] **M2** Device build: `./build.sh` produces `zoomy.fwsc`
  (identity `FM-1_4200`, ~97 KB app image); all fm1-base build
  checks pass (no doubles, no 64-bit division, register-access).
  **Not yet flashed** — no hardware test yet. First flash: back up
  with M‑Flasher, install stock V15 if needed, then
  `base/.venv/bin/python base/tools/fm1_install.py app/build/zoomy.fwsc`
  (or `./build.sh --install`). Check worst-block CPU on the meter,
  tune voices by ear against the web app, watch for screen tearing.
- [x] **M3** Browser emulator + installer site published:
  <https://garyburton.github.io/zoomy-fm1/> (`publish_site.sh app 0.1`
  → `gh-pages` branch; Emscripten via ~/emsdk, `PYTHON` must be
  `base/.venv/bin/python`). Republished since at 0.2 (samples),
  0.3 (emu persistence), 0.4 (click fix + synth retune). Still TODO
  before a public release:
  check `FM-1_42` isn't a taken identity prefix against the hub.
- [x] Sampled kits: packer + companion transfer + on-device playback
  (above); verified end-to-end on the host simulator (companion
  put/get byte-identical; boot from a flash image with a bundle).
  Browser emulator too: `emu = ["data", "image"]` keeps the data
  area in IndexedDB, and the app's own emu part
  (`app/web/emu/app.js`) adds Load/Unload samples… buttons that
  inject the bundle into the kept data area; verified in headless
  Chromium (load, reload, and browser-restart persistence). The
  0.4 click fix (ADPCM encoder bug) and synth-brightness retune are
  covered by DC/end-step/brightness regression tests.
- [x] **M5** Sound shaping: per-voice params (synth sets + sampled
  LEVEL/PITCH/ENV/TONE), TWEAK page UI with preview, ZM02 settings
  persistence, amber LCD palette. Verified by 947 host checks and
  emu screenshots (GRID + TWEAK pages, knob turn 100→102).
- [ ] **M4** Musical phase 2: sequencer MIDI out + clock in/out,
  Bluetooth MIDI (`ble = true` + `OBJ_BLE`), song mode (chain the
  patterns), per-voice tuning page.
