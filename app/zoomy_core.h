/* Zoomy core: the RT-223 recreation's musical engine, with no platform
 * dependency. Patterns, presets, the step sequencer timing and the
 * synthesized drum voices ported from the Zoomy web app
 * (../zoomy/src/lib/patterns.ts and audio/tone-engine.ts).
 *
 * This file is included by app.c (the fm1-base unity build) and is
 * also compiled standalone by tests/test_core.c on the host, where
 * ZOOMY_CORE_LIBM selects libm instead of fm1-base's fastmath.h.
 * Float only: the FM-1's FPU is single precision and doubles are
 * software-emulated there. No malloc, no flash access, so render
 * code is safe to call from the audio interrupt. */
#pragma once
#include <stdint.h>

#define Z_STEPS 16
#define Z_VOICES 10

/* Voice indices, in Zoomy's VOICE_IDS order (audio/types.ts):
 * hardware pad number = index, except the interleaved labels below. */
enum {
    Z_KICK = 0,     /* pad 0 */
    Z_TOM1,         /* pad 1 */
    Z_SNARE,        /* pad 2 */
    Z_TOM2,         /* pad 3 */
    Z_CLOSED_HAT,   /* pad 4 */
    Z_TOM3,         /* pad 5 */
    Z_OPEN_HAT,     /* pad 6 */
    Z_CRASH,        /* pad 7 */
    Z_EXTRA1,       /* pad 8 */
    Z_RIDE,         /* pad 9 */
    Z_NVOICE
};

extern const char *const Z_VOICE_NAMES[Z_NVOICE];      /* "KICK", ... */
extern const uint8_t Z_VOICE_PAD[Z_NVOICE];            /* RT-223 pad no. */
/* Rows in the Zoomy web sequencer's musical grouping order
 * (patterns.ts VOICES), as voice indices: */
extern const uint8_t Z_DISPLAY_ORDER[Z_NVOICE];

#define Z_BPM_MIN 40
#define Z_BPM_MAX 250
#define Z_KIT_COUNT 4

void z_init(float sample_rate_hz, uint32_t seed);
void z_set_bpm(int bpm);
int z_bpm(void);
void z_set_swing(int percent);          /* 0..50, delays odd 16ths */
int z_swing(void);
void z_set_kit(int kit);                /* 0..Z_KIT_COUNT-1 synth variation */
int z_kit(void);

/* Kit index: 0..3 are the synth kits above; 4..73 are the sample
 * factory kits 00..69 (only with a bundle attached, below - a voice
 * with no sample in the kit keeps its synth sound, as in the web
 * app). Without a bundle, indices >= 4 fall back to synth kit 0. */
void z_set_kit_index(int index);
int z_kit_index(void);
int z_attach_samples(const uint8_t *bundle, uint32_t len);  /* 1 = held a valid bundle */
int z_samples_present(void);
int z_sample_kit_count(void);           /* 70 with a bundle, else 0 */

void z_set_playing(int on);
int z_playing(void);
int z_current_step(void);               /* last step fired, -1 stopped */

/* pattern bits: bit s of word v = step s of voice v has a hit */
const uint16_t *z_pattern(void);
void z_pattern_set(const uint16_t words[Z_NVOICE]);
void z_toggle(int voice, int step);
void z_clear(void);
int z_load_preset(int index);           /* also sets its BPM; -1 if bad */
int z_preset_count(void);
const char *z_preset_name(int index);
void z_randomize(uint32_t seed);        /* port of zoomy's randomPattern() */

/* Per-voice sound-shaping parameters (the TWEAK page). Synth voices
 * have their own parameter sets (2-6 each); a sampled voice has
 * LEVEL/PITCH/ENV/TONE. Values persist per voice in the app's
 * settings record via the snapshot/restore pair. */
#define Z_PARAM_MAX 8
#define Z_SAMPLE_PARAM_MAX 4
typedef struct {
    const char *name;
    int16_t min, max, def;
} z_param_def_t;
int z_voice_is_sample(int voice);       /* sampled in the current kit */
int z_param_count(int voice);           /* active set for this voice now */
const z_param_def_t *z_param_def(int voice, int i);
int z_param_get(int voice, int i);      /* active set */
void z_param_set(int voice, int i, int v);
void z_params_snapshot(int16_t synth[Z_NVOICE][Z_PARAM_MAX],
                       int16_t sample[Z_NVOICE][Z_SAMPLE_PARAM_MAX]);
void z_params_restore(const int16_t synth[Z_NVOICE][Z_PARAM_MAX],
                      const int16_t sample[Z_NVOICE][Z_SAMPLE_PARAM_MAX]);

/* Trigger a voice now (audio thread or main; a retrigger restarts it,
 * like Tone's triggerAttackRelease). Velocity 0..1. */
void z_trigger(int voice, float velocity);

/* Render one mono sample (the app duplicates it to stereo; hats and
 * crash get a fixed width later). Call from the audio interrupt. */
float z_render_one(void);
void z_render_samples(float *dst, int n);

void z_silence(void);                    /* all voices off now (update/panic) */

uint32_t z_crc32(const uint8_t *data, uint32_t len);  /* zlib CRC-32 (companion files) */

/* Diagnostics for the host tests (and the on-screen CPU meter later). */
int z_voice_active(int voice);
float z_voice_env(int voice);
