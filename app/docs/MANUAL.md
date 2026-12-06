# Zoomy for the FM-1 — manual (draft)

A pocket recreation of the Zoom RhythmTrak RT-223 drum machine:
10 synthesized voices (kick, tom 1, snare, tom 2, closed hat, tom 3,
open hat, crash, extra 1, ride), a 16-step sequencer, starter patterns,
tap tempo and swing. Synth voices only — no samples yet.

## The screen

Amber RT-223-style LCD: big BPM top-right, pattern name, beat while
playing, and the 10×16 step grid (rows in musical order, labelled by
the RT-223 pad number). The footer shows kit, swing, selected voice
and volume. The currently playing step is outlined in white.

## Controls

| Control | What it does |
|---|---|
| PLAY | run / stop the sequencer |
| SEQ | toggle LIVE and GRID modes |
| Keys (LIVE) | first 10 piano keys play the 10 voices (velocity-sensitive) |
| White keys (GRID) | keys 1–16 toggle those steps for the selected voice; turning a step on plays it |
| SELECT encoder | tempo, 40–250 BPM |
| ALGO encoder | starter pattern: Rock / Funk / Electro (editing makes it CUSTOM) |
| PRESET encoder | synth kit: Studio / Rock / Electro / Jazz |
| K1 | selected voice (the GRID row) |
| K2 | swing, 0–50% |
| K3 / K4 | rotate the selected voice / whole pattern one step per detent |
| EDIT | randomize the pattern |
| GLO | clear the pattern |
| HOME | tap tempo (tap twice or more) |
| SAVE | store pattern + settings (lit while there are unsaved changes) |
| MASTER pot | volume |

MIDI in: GM drum notes (36 kick … 51 ride) and chromatic F3–C4 as pads.
Pad hits go out as GM drum notes. USB audio: the mix is recordable
over USB (fm1-base default).

Updating firmware: REC held at power-on = update mode. A full recovery
ladder is in the repository's `docs/RESEARCH.md` — back up your flash
with M-Flasher before experimenting.
