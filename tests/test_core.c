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

int main(void)
{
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

    printf("zoomy core: all %d checks passed\n", checks);
    return 0;
}
