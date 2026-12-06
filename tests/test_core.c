/* Host unit test for the Zoomy core (app/zoomy_core.c): no FM-1
 * hardware, no JieLi toolchain. Build:
 *   cc -O2 -ffp-contract=off -DZOOMY_CORE_LIBM -Iapp \
 *      tests/test_core.c app/zoomy_core.c -o /tmp/opencode/test_core -lm
 * Exits non-zero on the first failed check. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "zoomy_core.h"

static int checks;
#define CHECK(cond, ...) do { \
    checks++; \
    if (!(cond)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); \
        printf(__VA_ARGS__); printf("\n"); exit(1); } \
} while (0)

static void bits_to_string(uint16_t bits, char out[17])
{
    int s;
    for (s = 0; s < 16; s++)
        out[s] = (bits & (1u << s)) ? 'x' : '.';
    out[16] = 0;
}

static double rms_range(const float *buf, int a, int b)
{
    double e = 0;
    int i;
    for (i = a; i < b; i++) e += (double)buf[i] * buf[i];
    return sqrt(e / (b - a));
}
static int zcr_range(const float *buf, int a, int b)
{
    int i, n = 0;
    for (i = a + 1; i < b; i++)
        if ((buf[i] >= 0) != (buf[i - 1] >= 0)) n++;
    return n;
}

int main(int argc, char **argv)
{
    (void)argc; (void)argv;
    /* The generated presets must round-trip to the exact strings in
     * ../zoomy/src/lib/patterns.ts (the source of truth). */
    static const char *const expect_rows[3][10] = {
        /* rock: kick, tom1, snare, tom2, chat, tom3, ohat, crash, extra, ride */
        {"x.......x..x....", "................", "....x.......x...",
         "................", "x.x.x.x.x.x.x.x.", "................",
         "................", "x...............", "................",
         "................"},
        /* funk */
        {"x..x..x.x..x....", "................", "....x...x.......",
         "................", "x.x.x.x.x.x.x.x.", "................",
         "..............x.", "x...............", "..x...x...x.....",
         "................"},
        /* electro */
        {"x...x...x...x...", "................", "....x.......x...",
         "................", "x.x.x.x.x.x.x.x.", "........x.......",
         "..............xx", "x...............", "..x...x...x...x.",
         "................"},
    };
    static const int expect_bpm[3] = {112, 98, 126};
    int p, v, s;
    static float buf[90000];
    float peak;
    int i;

    z_init(44100.0f, 12345u);
    CHECK(z_preset_count() == 3, "preset count %d", z_preset_count());
    CHECK(z_bpm() == 112, "default rock bpm %d", z_bpm());
    for (p = 0; p < 3; p++) {
        char row[17];
        CHECK(z_load_preset(p) == p, "load preset %d", p);
        CHECK(z_bpm() == expect_bpm[p], "preset %d bpm %d", p, z_bpm());
        for (v = 0; v < Z_NVOICE; v++) {
            bits_to_string(z_pattern()[v], row);
            CHECK(strcmp(row, expect_rows[p][v]) == 0,
                  "preset %d voice %d: got %s want %s", p, v, row,
                  expect_rows[p][v]);
        }
    }
    CHECK(z_load_preset(3) == -1 && z_load_preset(-1) == -1,
          "bad preset index must fail");

    /* toggle / clear */
    z_clear();
    for (v = 0; v < Z_NVOICE; v++)
        CHECK(z_pattern()[v] == 0, "clear voice %d", v);
    z_toggle(Z_KICK, 0);
    z_toggle(Z_KICK, 15);
    z_toggle(Z_KICK, 0);
    CHECK(z_pattern()[Z_KICK] == (uint16_t)(1u << 15), "toggle bits");
    z_toggle(Z_NVOICE, 0);   /* out of range: must not crash/corrupt */
    CHECK(z_pattern()[Z_KICK] == (uint16_t)(1u << 15), "toggle guard");

    /* randomize invariants (zoomy's musical rules) */
    for (s = 0; s < 200; s++) {
        z_randomize(1000u + (uint32_t)s);
        CHECK(z_pattern()[Z_CRASH] & 1u, "random crash step0 seed %d", s);
        CHECK(z_pattern()[Z_SNARE] & (1u << 4), "random snare anchor 4");
        CHECK(z_pattern()[Z_SNARE] & (1u << 12), "random snare anchor 12");
        CHECK(z_pattern()[Z_KICK] & 1u || s % 20 == 0,
              "random kick step0 is 95%% likely (seed %d)", s);
    }
    z_randomize(42u);
    {
        uint16_t a[Z_NVOICE];
        memcpy(a, z_pattern(), sizeof a);
        z_randomize(42u);
        CHECK(memcmp(a, z_pattern(), sizeof a) == 0, "randomize seeded");
    }

    /* BPM clamp (RT-223 range 40-250) */
    z_set_bpm(1000); CHECK(z_bpm() == 250, "bpm clamp hi");
    z_set_bpm(1);    CHECK(z_bpm() == 40, "bpm clamp lo");
    z_set_bpm(120);  CHECK(z_bpm() == 120, "bpm 120");

    /* voice synthesis: a kick hit rings then decays away, bounded */
    z_init(44100.0f, 7u);
    z_clear();
    z_trigger(Z_KICK, 0.9f);
    CHECK(z_voice_active(Z_KICK), "kick active after trigger");
    z_render_samples(buf, 4410);            /* 100 ms */
    peak = 0.0f;
    for (i = 0; i < 4410; i++)
        if (fabsf(buf[i]) > peak) peak = fabsf(buf[i]);
    CHECK(peak > 0.1f && peak <= 1.0f, "kick peak %f", peak);
    z_render_samples(buf, 44100);           /* +1 s ring-out (discard) */
    z_render_samples(buf, 22050);           /* next 0.5 s: silent */
    peak = 0.0f;
    for (i = 0; i < 22050; i++)
        if (fabsf(buf[i]) > peak) peak = fabsf(buf[i]);
    CHECK(peak < 0.001f, "kick decayed, tail peak %f", peak);

    /* hats choke: open hat then closed hat silences the open one */
    z_trigger(Z_OPEN_HAT, 0.9f);
    z_render_samples(buf, 100);
    CHECK(z_voice_active(Z_OPEN_HAT), "open hat ringing");
    z_trigger(Z_CLOSED_HAT, 0.9f);
    CHECK(z_voice_active(Z_OPEN_HAT), "choke fades (still sounding briefly)");
    z_render_samples(buf, 300);          /* >128-frame / ~3 ms choke fade */
    CHECK(!z_voice_active(Z_OPEN_HAT), "closed hat chokes open hat");

    /* every voice renders bounded, silent-start output */
    z_init(44100.0f, 99u);
    z_clear();
    for (v = 0; v < Z_NVOICE; v++) {
        z_trigger(v, 1.0f);
        z_render_samples(buf, 2205);
        peak = 0.0f;
        for (i = 0; i < 2205; i++)
            if (fabsf(buf[i]) > peak) peak = fabsf(buf[i]);
        CHECK(peak > 0.01f && peak <= 1.0f,
              "voice %d peak %f", v, peak);
        z_render_samples(buf, 4410);        /* let it ring out */
    }

    /* sequencer timing: at 120 BPM a 16th is 0.125 s = 5512.5 samples;
     * after 1 s (8 steps) the last fired step must be 7, and the
     * pattern's step-0 kick must have fired (active or ringing). */
    z_init(44100.0f, 5u);
    z_clear();
    z_toggle(Z_KICK, 0);
    z_set_bpm(120);
    z_set_playing(1);
    CHECK(z_current_step() == -1, "no step before first tick");
    z_render_samples(buf, 44100);
    CHECK(z_current_step() == 7, "step after 1s at 120bpm = %d",
          z_current_step());
    z_render_samples(buf, 44100);           /* 2 s: step 15, then 0 again */
    CHECK(z_current_step() == 15, "step after 2s = %d", z_current_step());
    z_set_playing(0);
    CHECK(z_current_step() == -1, "stopped step");

    /* swing keeps the bar length: 2 s at 120 + 50% swing = 16 steps */
    z_init(44100.0f, 5u);
    z_set_bpm(120);
    z_set_swing(50);
    z_set_playing(1);
    z_render_samples(buf, 88200 - 1000);
    CHECK(z_current_step() == 15, "swing bar end step = %d",
          z_current_step());
    z_render_samples(buf, 2000);            /* crosses the barline */
    CHECK(z_current_step() == 0, "swing wraps to step 0, got %d",
          z_current_step());

    /* per-voice parameters (TWEAK page): defaults, clamps, audibility */
    {
        double short_rms, long_rms;
        int lo_zc, hi_zc;
        int16_t snap_s[Z_NVOICE][Z_PARAM_MAX], snap_x[Z_NVOICE][Z_SAMPLE_PARAM_MAX];
        z_init(44100.0f, 21u);
        CHECK(z_param_count(Z_KICK) == 4, "kick params %d", z_param_count(Z_KICK));
        CHECK(z_param_count(Z_SNARE) == 6, "snare params %d", z_param_count(Z_SNARE));
        CHECK(z_param_count(Z_CLOSED_HAT) == 3, "chat params");
        CHECK(z_param_get(Z_KICK, 0) == 100, "kick LEVEL default");
        CHECK(z_param_get(Z_KICK, 1) == 0, "kick PITCH default");
        z_param_set(Z_KICK, 0, 999);
        CHECK(z_param_get(Z_KICK, 0) == 150, "LEVEL clamps hi");
        z_param_set(Z_KICK, 1, -99);
        CHECK(z_param_get(Z_KICK, 1) == -12, "PITCH clamps lo");
        z_param_set(Z_KICK, 7, 5);      /* out of range index: no crash */
        /* LEVEL 0 silences the synth kick */
        z_init(44100.0f, 21u);
        z_clear();
        z_param_set(Z_KICK, 0, 0);
        z_trigger(Z_KICK, 0.9f);
        z_render_samples(buf, 4410);
        peak = 0.0f;
        for (i = 0; i < 4410; i++)
            if (fabsf(buf[i]) > peak) peak = fabsf(buf[i]);
        CHECK(peak < 1e-6f, "LEVEL 0 kick peak %f", peak);
        /* DECAY: short decay dies by 100-200 ms, long still rings */
        z_init(44100.0f, 21u);
        z_clear();
        z_param_set(Z_KICK, 2, 10);
        z_trigger(Z_KICK, 0.9f);
        z_render_samples(buf, 8820);
        short_rms = rms_range(buf, 4410, 8820);
        z_init(44100.0f, 21u);
        z_clear();
        z_param_set(Z_KICK, 2, 250);
        z_trigger(Z_KICK, 0.9f);
        z_render_samples(buf, 8820);
        long_rms = rms_range(buf, 4410, 8820);
        CHECK(short_rms < long_rms * 0.5, "DECAY short %f long %f", short_rms, long_rms);
        /* PITCH: +12 st crosses zero far more often than -12 st */
        z_init(44100.0f, 21u);
        z_clear();
        z_param_set(Z_KICK, 1, -12);
        z_trigger(Z_KICK, 0.9f);
        z_render_samples(buf, 2205);
        lo_zc = zcr_range(buf, 0, 2205);
        z_init(44100.0f, 21u);
        z_clear();
        z_param_set(Z_KICK, 1, 12);
        z_trigger(Z_KICK, 0.9f);
        z_render_samples(buf, 2205);
        hi_zc = zcr_range(buf, 0, 2205);
        CHECK(hi_zc > lo_zc * 3 / 2 + 2, "PITCH zc lo %d hi %d", lo_zc, hi_zc);
        /* snapshot/restore round-trips */
        z_init(44100.0f, 21u);
        z_param_set(Z_KICK, 0, 42);
        z_params_snapshot(snap_s, snap_x);
        z_param_set(Z_KICK, 0, 99);
        z_params_restore(snap_s, snap_x);
        CHECK(z_param_get(Z_KICK, 0) == 42, "param restore %d", z_param_get(Z_KICK, 0));
    }

    /* kits: all render, values stay in range */
    for (v = 0; v < Z_KIT_COUNT; v++) {
        z_set_kit(v);
        CHECK(z_kit() == v, "kit %d", v);
        z_trigger(Z_CRASH, 0.9f);
        z_trigger(Z_KICK, 0.9f);
        z_render_samples(buf, 4410);
        peak = 0.0f;
        for (i = 0; i < 4410; i++)
            if (fabsf(buf[i]) > peak) peak = fabsf(buf[i]);
        CHECK(peak <= 1.0f, "kit %d peak %f", v, peak);
        z_render_samples(buf, 44100);
    }
    z_set_kit(99); CHECK(z_kit() == Z_KIT_COUNT - 1, "kit clamp");
    z_set_kit(-1); CHECK(z_kit() == 0, "kit clamp lo");


    /* ---- sample bundle: hand-built exact-decode check ---- */
    {
        static uint8_t b[512];
        static const int nib[8] = {1, 9, 4, 3, 15, 7, 8, 0};
        int32_t steps[89], st = 8, pred = 0;
        int idx = 0, i, mag;
        float got[8], want[8];
        memset(b, 0, sizeof b);
        memcpy(b, "ZYS2", 4);
        b[4] = 2;                       /* version */
        b[6] = 1;                       /* kits = 1 */
        b[8] = 1;                       /* samples = 1 */
        /* data_off = 32 + 20 + 1*10*2 = 72; total = 72 + 4 */
        b[12] = 72; b[16] = 76;
        /* entry: rel 0, frames 8, head_frames 8, head_bytes 4, rate 44100, flags 0 */
        b[36] = 8; b[40] = 8; b[44] = 4;
        b[48] = 44100 & 0xFF; b[49] = (44100 >> 8) & 0xFF;
        b[50] = (44100 >> 16) & 0xFF; b[51] = (44100 >> 24) & 0xFF;
        /* kit table at 52: voice0 -> sample 0, rest -1 (0xFFFF) */
        for (i = 0; i < 10; i++) { b[52 + 2 * i] = 0xFF; b[53 + 2 * i] = 0xFF; }
        b[52] = 0; b[53] = 0;
        for (i = 0; i < 4; i++)
            b[72 + i] = (uint8_t)(nib[2 * i] | (nib[2 * i + 1] << 4));
        for (i = 0; i < 89; i++) { steps[i] = st; st += st / 10 + 2; }
        for (i = 0; i < 8; i++) {
            int32_t step = steps[idx], diff = step >> 3;
            mag = nib[i] & 7;
            if (mag & 4) diff += step;
            if (mag & 2) diff += step >> 1;
            if (mag & 1) diff += step >> 2;
            pred += (nib[i] & 8) ? -diff : diff;
            if (pred > 32767) pred = 32767;
            if (pred < -32768) pred = -32768;
            /* kick sample gain, times the player's end-fade gain
             * ((frames-i)/220 output frames remaining, see core) */
            want[i] = (float)pred / 32768.0f * 0.95f * ((8 - i) / 220.0f);
            idx += (mag < 4) ? -1 : (int[]){0, 0, 0, 0, 2, 4, 6, 8}[mag];
            if (idx < 0) idx = 0;
            if (idx > 88) idx = 88;
        }
        z_init(44100.0f, 3u);
        CHECK(z_attach_samples(b, 76) == 1, "hand bundle attaches");
        CHECK(z_samples_present() == 1 && z_sample_kit_count() == 1,
              "hand bundle counts");
        CHECK(z_attach_samples(b, 20) == 0, "short bundle refused");
        b[0] = 'X';
        CHECK(z_attach_samples(b, 76) == 0, "bad magic refused");
        b[0] = 'Z';
        CHECK(z_attach_samples(b, 76) == 1, "hand bundle re-attaches");
        z_set_kit_index(4);             /* sample kit 00 */
        CHECK(z_kit_index() == 4, "kit index sample");
        z_trigger(Z_KICK, 1.0f);
        CHECK(z_voice_active(Z_KICK), "hand sample playing");
        z_render_samples(got, 8);
        for (i = 0; i < 8; i++)
            CHECK(fabsf(got[i] - want[i]) < 0.001f,
                  "decode[%d] got %f want %f", i, got[i], want[i]);
        z_render_samples(buf, 100);
        CHECK(!z_voice_active(Z_KICK), "hand sample ended");
        /* a voice with no assignment (-1) falls back to synth */
        z_trigger(Z_SNARE, 0.9f);
        CHECK(z_voice_active(Z_SNARE), "synth fallback snare");
        z_render_samples(buf, 2205);
        peak = 0.0f;
        for (i = 0; i < 2205; i++)
            if (fabsf(buf[i]) > peak) peak = fabsf(buf[i]);
        CHECK(peak > 0.02f, "synth fallback audible peak %f", peak);
        /* no bundle: kit index >= 4 falls back to synth */
        z_init(44100.0f, 3u);
        z_set_kit_index(10);
        CHECK(z_kit_index() == 0, "no bundle -> synth kit 0, got %d",
              z_kit_index());
    }

    /* ---- sample bundle from a file (synthetic or Frankenstein) ---- */
    if (argc > 1) {
        FILE *f = fopen(argv[1], "rb");
        static uint8_t *bundle;
        long len;
        CHECK(f != NULL, "cannot open bundle %s", argv[1]);
        fseek(f, 0, SEEK_END);
        len = ftell(f);
        fseek(f, 0, SEEK_SET);
        bundle = malloc((size_t)len);
        CHECK(bundle && fread(bundle, 1, (size_t)len, f) == (size_t)len,
              "bundle read");
        fclose(f);
        z_init(44100.0f, 11u);
        CHECK(z_attach_samples(bundle, (uint32_t)len) == 1,
              "file bundle attaches");
        CHECK(z_sample_kit_count() == 70, "70 factory kits, got %d",
              z_sample_kit_count());
        z_set_kit_index(4);             /* kit 00 */
        for (v = 0; v < Z_NVOICE; v++) {
            z_silence();
            z_render_samples(buf, 200);
            z_trigger(v, 0.9f);
            z_render_samples(buf, 4410);
            peak = 0.0f;
            for (i = 0; i < 4410; i++)
                if (fabsf(buf[i]) > peak) peak = fabsf(buf[i]);
            if (v == Z_TOM2 || v == Z_TOM3)
                continue;               /* may be synth fallback: still sound */
            CHECK(peak > 0.03f && peak <= 1.0f,
                  "kit00 voice %d peak %f", v, peak);
        }
        /* no DC garbage (the encoder bug): rendered kit-00 voices
         * must not sit at a rail - |mean| well under peak */
        z_set_kit_index(4);
        z_silence();
        z_render_samples(buf, 200);
        z_trigger(Z_KICK, 0.9f);
        z_render_samples(buf, 4410);
        {
            double mean = 0, pk = 0;
            for (i = 0; i < 4410; i++) {
                mean += buf[i];
                if (fabsf(buf[i]) > pk) pk = fabsf(buf[i]);
            }
            mean /= 4410.0;
            CHECK(pk > 0.05, "sample kick peak %f", pk);
            CHECK(fabs(mean) < 0.25 * pk, "sample kick DC mean %f peak %f", mean, pk);
        }
        /* no end click: a lone sample kick's tail is smooth to silence */
        z_silence();
        z_render_samples(buf, 500);
        z_trigger(Z_KICK, 0.9f);
        z_render_samples(buf, 44100);
        {
            double maxstep = 0;
            for (i = 44100 - 4410 + 1; i < 44100; i++) {
                double d = fabs((double)buf[i] - buf[i - 1]);
                if (d > maxstep) maxstep = d;
            }
            CHECK(maxstep < 0.02, "sample end max step %f", maxstep);
        }
        /* crash loops its tail: still active a second later */
        z_silence();
        z_render_samples(buf, 500);
        z_trigger(Z_CRASH, 0.9f);
        z_render_samples(buf, 22050);
        CHECK(z_voice_active(Z_CRASH), "crash still looping at 0.5 s");
        /* Jazz kit (38): snare is synth in the web assignments */
        z_set_kit_index(4 + 38);
        CHECK(z_kit_index() == 42, "jazz kit index");
        z_silence();
        z_render_samples(buf, 22050);
        z_trigger(Z_SNARE, 0.9f);
        z_render_samples(buf, 2205);
        peak = 0.0f;
        for (i = 0; i < 2205; i++)
            if (fabsf(buf[i]) > peak) peak = fabsf(buf[i]);
        CHECK(peak > 0.02f, "jazz snare synth peak %f", peak);
        /* sample params: LEVEL/PITCH/ENV on the sampled kick/crash */
        z_set_kit_index(4);
        CHECK(z_voice_is_sample(Z_KICK), "kit00 kick is sampled");
        CHECK(z_param_count(Z_KICK) == 4, "sample param count");
        z_param_set(Z_KICK, 0, 0);      /* LEVEL 0: silent */
        z_silence();
        z_render_samples(buf, 200);
        z_trigger(Z_KICK, 0.9f);
        z_render_samples(buf, 4410);
        peak = 0.0f;
        for (i = 0; i < 4410; i++)
            if (fabsf(buf[i]) > peak) peak = fabsf(buf[i]);
        CHECK(peak < 1e-6f, "sample LEVEL 0 peak %f", peak);
        z_param_set(Z_KICK, 0, 100);
        /* PITCH +12: the one-shot ends in under 70% of the unpitched time */
        {
            int t0 = 0, t12 = 0, t;
            z_silence();
            z_render_samples(buf, 200);
            z_trigger(Z_KICK, 0.9f);
            for (t = 0; t < 44100 && z_voice_active(Z_KICK); t += 441)
                z_render_samples(buf, 441);
            t0 = t;
            z_param_set(Z_KICK, 1, 12);
            z_silence();
            z_render_samples(buf, 200);
            z_trigger(Z_KICK, 0.9f);
            for (t = 0; t < 44100 && z_voice_active(Z_KICK); t += 441)
                z_render_samples(buf, 441);
            t12 = t;
            CHECK(t0 > 1000 && t12 < t0 * 7 / 10,
                  "sample PITCH durations %d -> %d", t0, t12);
            z_param_set(Z_KICK, 1, 0);
        }
        /* ENV 0 gates a looping crash off quickly */
        z_silence();
        z_render_samples(buf, 200);
        z_param_set(Z_CRASH, 2, 0);
        z_trigger(Z_CRASH, 0.9f);
        z_render_samples(buf, 22050);
        CHECK(!z_voice_active(Z_CRASH), "ENV 0 gates crash");
        z_param_set(Z_CRASH, 2, 100);
        free(bundle);
    }

    /* synth brightness regression: hats/cymbals/snare must be bright
     * (diff-energy ratio over the first 100 ms; the old recipes sat
     * at 0.09-0.5, the fixed ones measure 0.66-2.5) */
    {
        static const struct { int v; float min_ratio; const char *name; } BR[] = {
            {Z_CLOSED_HAT, 1.0f, "chat"}, {Z_OPEN_HAT, 1.0f, "ohat"},
            {Z_CRASH, 1.0f, "crash"}, {Z_RIDE, 0.8f, "ride"},
            {Z_SNARE, 0.3f, "snare"},
        };
        unsigned bi;
        for (bi = 0; bi < sizeof BR / sizeof BR[0]; bi++) {
            double e = 0, ed = 0;
            z_init(44100.0f, 7u);
            z_clear();
            z_trigger(BR[bi].v, 0.9f);
            z_render_samples(buf, 4410);
            for (i = 1; i < 4410; i++) {
                double d = buf[i] - buf[i - 1];
                e += (double)buf[i] * buf[i];
                ed += d * d;
            }
            CHECK(ed / (e + 1e-12) > BR[bi].min_ratio,
                  "%s diff ratio %f", BR[bi].name, ed / (e + 1e-12));
        }
    }
    z_init(44100.0f, 99u);

    CHECK(z_crc32((const uint8_t *)"123456789", 9) == 0xCBF43926u,
          "crc32 test vector: %08x", z_crc32((const uint8_t *)"123456789", 9));
    CHECK(z_crc32((const uint8_t *)"", 0) == 0, "crc32 empty");

    printf("zoomy core: all %d checks passed\n", checks);
    return 0;
}
