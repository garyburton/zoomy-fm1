# MVAVE FM-1 custom firmware: research notes (2026-12-06)

How the FM-1 works, why it exploded as a hackable synth in late 2026, and
how custom firmware is built for it. Sources are linked at the end; the
community wiki (fm1-dev.github.io/wiki) is the living reference and most
facts below are tagged there as `[HW]`/`[SDK]`/`[CODE]`/`[RE]`.

> Flashing unofficial firmware is at your own risk. Single flash bank, no
> debug header. Back up the whole flash first (M-Flasher) and read the
> recovery ladder in §5 before installing anything.

> Project-specific status and milestones live in `docs/PORTING.md`;
> this page is the dated (2026-12-06) research snapshot behind them.

## 1. The hardware

The FM-1 is a ~$70 pocket FM synth (also sold as Cuvave): 6-operator FM
engine, DX7 SysEx compatibility, 32 algorithms, 27 silicone piano keys
(F3–G5), a 240×240 colour TFT, built-in speaker, effects, arpeggiator and
step sequencer. Underneath:

| Piece | Fact |
|---|---|
| SoC | JieLi **AC791N** (WL82 family), pi32v2 CPUs: **two cores**, single-precision FPU (`-mcpu=r3 -mfprev1`), ~360 MHz under the V15 bootloader (320 MHz under V16's) |
| RAM | 578 KB on-chip SRAM (`0x01C00000` window used by firmwares), **no external RAM** |
| Flash | 1 MiB SPI NOR, executed in place (XIP). Puya P25Q80H (`856014`) on early units; **UC25HQ80 (`B36014`) on some units since ~autumn 2026** (probably inside the SoC package). Chip key `0x980F` |
| Screen | 240×240 ST7789-class TFT, RGB565, SPI1 (PC9 CLK, PC10 MOSI, PC7 CS, PC8 D/C), backlight PA2. **No tearing-effect line.** Newer units (logo under screen) need M-VAVE's full panel init or colours wash out |
| Controls | 27 keys + 14 buttons in one diode matrix (two 74HC595s), **7 quadrature encoders (turn-only, no push)**, MASTER pot on ADC (PB6), battery divider PB1, headphone switch PB5. Key LEDs multiplexed with the matrix. No velocity sensor — but firmware (fm1-base `APP_TOUCH`) reads velocity + per-key pressure from the scan ADC with no hardware change |
| Audio | ALNK0 (I2S-style) double-buffered DMA, PC0 MCLK/PC1 BCLK/PC2 LRCK/PC6 data to a likely Cirrus CS4344 DAC + speaker amp. Sample rate is **44,117.6 Hz** (24 MHz / 544), +400 ppm. Format: stereo signed Q23 in `int32_t` (not shifted left 8) |
| Radio/USB | WiFi 802.11b/g/n + Bluetooth 5.0 on JieLi's closed stacks (BLE *or* WiFi, not both, on those); USB full-speed: MIDI device `4C4A:C755`, USB audio, and a mask-ROM download mode (`4C4A:8057`) |
| Debug | **No debug header.** Recovery is USB-only (§5) |

## 2. Why so much custom firmware, so fast

The stock firmware (V15, then V16 on 2026‑10‑21: 8 parts, 20-voice
polyphony, 64-step patterns) was reverse-engineered within weeks
(FM-1-RE, the `aroum/fm1-custom-fw` hub): a Dexed/msfa-derived FM engine
on an RTOS. Crucially, **firmware updates travel over USB-MIDI SysEx** —
M-VAVE's own updater protocol — so anyone who re-implements that
protocol can flash anything. The update loader + package format
(`.fwsc`, SFC-encrypted) were documented, and the scene compounded:

- **Felucca** (Hügelton Instruments) — a complete multi-engine synth
  firmware (13 engines: 6-op FM, VA, phase distortion, chiptune,
  sampler, granular, physical modelling, organ, drums…), 4 tracks,
  64-step sequencer, song mode, USB audio, web installer/editor.
  GPL-3.0. Most community firmwares **fork Felucca**: SLOOP (groovebox),
  X0X (TB-303/TR grooveboxes), FoMni (Omnichord), ChoralRoot,
  Big Beat Studio, GHOSTBOX derivatives, dozens more — see
  `cicloid/awesome-fm-1`. Felucca is **no longer actively maintained**
  (since 2026‑11‑24); platform fixes moved to the shared layer below.
- **felucca-bsp** — the hardware layer extracted from Felucca
  (MPL-2.0): clock, interrupts, flash (both chip IDs), USB, the update
  loader with a *fast install* (only changed 4 KiB sectors, resumable),
  packaging.
- **fm1-base** (Charles Vestal, MPL-2.0) — felucca-bsp plus a platform
  API (`plat.h`), a **host simulator** and **browser emulator** that run
  the same app C code, optional BLE/WiFi/USB-audio/dual-core, tools to
  build/package/install. New firmwares (CTL-1, LOOM-8, Optimist ≥0.4.1…)
  build on it; an app may keep any licence (Ableton Link builds are the
  GPL exception).
- **FM1 Open** — M-VAVE's *official* open firmware (Oct 2026): GPL-3.0
  app + linking exception over a binary engine SDK, Windows-only build,
  browser workbench. It legitimised the scene; most new work uses
  fm1-base instead.
- **m-bootloader / M-Flasher** — a community bootloader with a recovery
  menu and MIDI-mode reinstall; M-Flasher backs up the whole 1 MiB
  flash. The **FM-1 Firmware Hub** installs any open firmware from
  Chrome/Edge in one click.

## 3. How a custom firmware is made

```
your app C code (app_render in the audio IRQ, app_frame UI ~60 fps)
  └─ plat.h (fm1-base) ─ felucca-bsp ─ JieLi AC79 SDK pieces
build: JieLi clang 4.0.1 (pi32v2, -mfprev1) on Linux x86-64
       (+ 3 SDK files: uboot.boot, cfg_tool.bin, cfg/eq_cfg_hw.bin)
       link at 0x02000120 → app.bin → wrapped with an update loader
       into NAME.fwsc (SFC-encrypted package, identity FM-1_xxxx)
install: USB-MIDI SysEx from Chrome/Edge (Web MIDI) or fm1_install.py;
         the running firmware's loader writes flash, you can always
         go back to stock V15/V16 the same way
```

Rules that shape the code (the wiki's Programming Guide):

- Audio renders **inside the ALNK0 interrupt**: 128 frames/2.9 ms
  (Felucca, FM1 Open) or 256/5.8 ms (fm1-base template, Dinghy).
  Measure the *worst* block; shed voices rather than drop out.
- **No `double`** (software-emulated; builds check the link map), no
  64-bit division (`__udivdi3` isn't linked — we hit this), no flash
  access from the audio path while flash is busy/erasing.
- Draw the screen in strips into RAM and DMA them; there is no TE line.
- A firmware needs a working update path (and a held-key rescue) or it
  locks the unit to itself until ROM download mode.
- Same app code runs in the host simulator (scripted keys/encoders/
  MIDI → WAV + PNG + expectations) — this is how Zoomy is tested here.

Toolchain notes: JieLi's hosts geo-block some regions and the licence
doesn't allow redistributing the toolchain — fetch it pinned by hash
(`base/tools/setup_toolchain.sh`, `toolchain.lock`) and keep it local.
An open LLVM fork (`pi32v2-isa`) builds several firmwares with no
JieLi binaries. On macOS, fm1-base builds run the toolchain in a
pinned container; on Linux x86-64 it runs natively (this machine).

## 4. Choosing a base (why fm1-base for Zoomy)

| Base | Licence | State | Fit |
|---|---|---|---|
| **fm1-base** (chosen) | MPL-2.0, app any licence | beta, very active | Clean `plat.h`, host+web sims, shared felucca-bsp fixes, velocity keys, USB audio/MIDI. We write Zoomy's own drum DSP, so no GPL engine needed |
| Felucca + forks | GPL-3.0-only | unmaintained upstream | Ready engines incl. drums/sampler, proven sequencer — but the whole firmware stays GPL and the platform copy goes stale |
| Dinghy | GPL-3.0 | active | Documented plumbing, GNU-friendly learning base; same GPL lock-in |
| foma | GPL-3.0 | quiet | Docker-only, Arduino-like API; small |
| FM1 Open (M-VAVE) | GPL + SDK exception, binary engine | quiet since Oct | Official path, Windows-only build |
| fm1-nes / SDK-direct | Apache/GPL mix | dormant | Reading the JieLi RTOS; app-only updates |

Licence guardrail from the wiki: MPL-2.0 files may join a GPL work
(file-by-file), but GPL engine/sequencer code taken from a Felucca
fork makes the firmware GPL-3.0 as a whole. Zoomy's web voices are
Tone.js synths we are re-implementing from their published parameters,
so fm1-base + our own C core keeps the port MPL-2.0 and clean.

## 5. Risks & recovery (read before flashing)

- **Back up first** with M-Flasher (whole 1 MiB). Label backups
  yourself — two units have reported the same unit-id.
- **UC25HQ80 flash units**: firmware that only knows the Puya ID
  (`856014`) can't save or update on them. Use a base that accepts
  both (`856014` and `B36014`) — felucca-bsp/fm1-base do.
- **Newer screens** need M-VAVE's full ST7789V init (fm1-base
  `lcd_panel`, on by default) or colours go washed-out/red-less.
- **V15 vs V16** use flash differently; switching can erase saved
  projects/samples, and V16→V15 without a backup garbles presets.
  Most custom installers expect V15 first.
- Ladder: another firmware over USB-MIDI → platform update loader
  (fm1-base: **REC held at power-on**) → ROM download mode
  (`OCT−`+`OCT+` 5 s on Felucca-family; `4C4A:8057`) with M-Flasher /
  `fm1_rescue` / MvaveFM1Unbricker → m-bootloader MIDI mode →
  USB_KEY dongle (`0x16EF` pulse, e.g. FM-1 Transporter RP2040) or a
  second working FM-1 via M-Unbricker. Full ladder: wiki/Recovery.

## Sources

- FM-1 Firmware Developers' Wiki — <https://fm1-dev.github.io/wiki/>
  (Hardware Overview, Getting Started, Choosing a Base, FM1-Base,
  Programming Guide, Display, Controls, Audio Output, Recovery,
  Simulators and Emulators)
- Awesome M-VAVE FM-1 — <https://github.com/cicloid/awesome-fm-1>
- fm1-base — <https://github.com/charlesvestal/fm1-base> ·
  felucca-bsp — <https://github.com/hugelton/felucca-bsp> ·
  Felucca — <https://github.com/hugelton/Felucca> ·
  FM1 Open — <https://github.com/m-vave/fm1_open>
- Hackaday, "The FM-1: Open Source Hacked Open…" (2026-11-17);
  Ars Technica, "From impulse purchase to pocket studio: the M-Vave
  FM-1" (2026-10); SynthAnatomy on FM-1 Open (2026-10)
