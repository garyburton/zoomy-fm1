# Zoomy for the FM-1 — manual (draft)

A pocket recreation of the Zoom RhythmTrak RT-223 drum machine:
10 voices (kick, tom 1, snare, tom 2, closed hat, tom 3, open hat,
crash, extra 1, ride), a 16-step sequencer, starter patterns, tap
tempo and swing. The voices are synthesized in the firmware by
default; load a Zoomy sample pack (below) and the RT-223's 70 factory
kits (00 BASIC ... 69 SFX 2) join the kit list, sample assignments
exactly as in the web app.

## The screen

Amber RT-223-style LCD: big BPM top-right, pattern name, beat while
playing, and the 10×16 step grid (rows in musical order, labelled by
the RT-223 pad number). The footer shows kit, swing, selected voice
and volume. The currently playing step is outlined in white.

## Controls

| Control | What it does |
|---|---|
| PLAY | run / stop the sequencer |
| SEQ | cycle LIVE → GRID → TWEAK modes |
| Keys (LIVE) | first 10 piano keys play the 10 voices (velocity-sensitive) |
| White keys (GRID) | keys 1–16 toggle those steps for the selected voice; turning a step on plays it |
| SELECT encoder | tempo, 40–250 BPM |
| ALGO encoder | starter pattern: Rock / Funk / Electro (editing makes it CUSTOM) |
| PRESET encoder | kit: Studio / Rock / Electro / Jazz, then (with samples loaded) 00 BASIC ... 69 SFX 2 |
| K1 | selected voice (the GRID row) |
| K2 | swing, 0–50% |
| K3 / K4 | rotate the selected voice / whole pattern one step per detent |
| EDIT | randomize the pattern |
| GLO | clear the pattern |
| HOME | tap tempo (tap twice or more) |
| SAVE | store pattern + settings (lit while there are unsaved changes) |
| MASTER pot | volume |

## Sound shaping (TWEAK mode)

Press SEQ until the screen says TWEAK. It shows the selected voice's
parameters, four to a page, each labelled with the encoder that turns
it (**SELECT / ALGO / PRESET / K1**). **K2** moves between pages,
**K3** chooses the voice, **K4** cycles the kit. Piano keys audition
voices as in LIVE; turning a parameter previews the voice while
stopped. Parameters are saved per voice with SAVE (synth and sampled
shaping are stored separately).

Synth voices have their own sets: kick LEVEL/PITCH/DECAY/CLICK;
toms LEVEL/PITCH/DECAY/TONE (pitch glide); snare LEVEL/DECAY/
PITCH/SNAP/BODY/BRIGHT; hats LEVEL/DECAY/BRIGHT; crash LEVEL/
DECAY/BRIGHT/METAL; ride LEVEL/DECAY/PING/STICK; extra LEVEL/
PITCH/DECAY/WAVE. Sampled voices get LEVEL, PITCH (±12 semitones),
ENV (decay gate; 100 = unshaped) and TONE (brightness).

MIDI in: GM drum notes (36 kick … 51 ride) and chromatic F3–C4 as pads.
Pad hits go out as GM drum notes. USB audio: the mix is recordable
over USB (fm1-base default).

Updating firmware: REC held at power-on = update mode. A full recovery
ladder is in the repository's `docs/RESEARCH.md` — back up your flash
with M-Flasher before experimenting.

## Loading a sample pack (the Frankenstein zip)

The firmware ships synth-only. To add the sampled kits, exactly as
the web app builds them from your uploaded pool:

1. On your computer, pack the zip (never commit the result — the
   samples are yours, not ours to redistribute):
   `python3 tools/pack_samples.py ~/Downloads/Zoomy_Frankenstein_Samples.zip samples.bin`
2. Stop playback on the FM-1 (PLAY = stopped), connect USB, and
   upload `samples.bin` to the file named **samples** — either on
   the [companion page](https://garyburton.github.io/zoomy-fm1/companion/)
   of this site, or with
   `fm1-base/tools/fm1_companion.py put samples.bin samples`.
   In the browser emulator, use the **Load samples…** button in
   the page bar instead (same bundle file): the page reloads with
   the samples in its flash, kept across reloads and browser
   restarts in IndexedDB. The companion page also reaches an open
   emulator tab as a virtual device.
   The screen says SAMPLES LOADED. Deleting the file (companion
   `rm samples`) returns to synth-only.

Kit assignments follow the web app: factory kit N rotates through
the pool's source kits (RT-234 A/B, MRT-3B kits), Jazz kits keep
synth snare/hats, Voice Percussion substitutes a clap/rim sound.
Samples are trimmed, resampled (kick/toms 11 kHz, the rest 22 kHz)
and ADPCM-packed to fit the FM-1's flash; crash/open-hat/ride tails
loop. Turning PRESET past Jazz cycles the 70 kits by their RT-223
names. Settings remember the selected kit across power cycles —
a sample kit selected while no bundle is loaded falls back to
Studio.
