/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 the Zoomy FM-1 contributors */
/* Zoomy for the FM-1: the RT-223-style drum machine from the Zoomy web
 * app (../zoomy), on fm1-base. Part of the unity build (device/unity.c,
 * host/plat_host.c), after the platform: gfx.c and announce.c are in scope.
 *
 * Panel mapping (the FM-1 has piano keys, not RT-223 pads):
 *   PLAY            run / stop the 16-step sequencer
 *   SEQ             LIVE <-> GRID mode
 *   LIVE: keys F3.. (first 10) audition the 10 voices, velocity-sensitive
 *   GRID: white keys 1-16 toggle that step for the selected voice,
 *         turning a step on auditions it
 *   SELECT encoder  tempo (BPM 40-250, the RT-223 range)
 *   ALGO encoder    starter pattern (Rock / Funk / Electro)
 *   PRESET encoder  kit: synth variations (Studio / Rock / Electro / Jazz),
 *                   then sampled factory kits 00-69 when a bundle is loaded
 *   K1              selected voice (the GRID row)
 *   K2              swing 0-50%
 *   K3 / K4         rotate the selected voice / the whole pattern one step
 *   EDIT            randomize (the web app's FUNCTION adaptation)
 *   GLO             clear the pattern
 *   HOME            tap tempo
 *   SAVE            store pattern + settings to flash (lit while unsaved)
 *   MASTER pot      master volume (the platform render gain)
 * The other buttons (FX LVL LFO ARP REC OCT- OCT+) only announce
 * themselves for now; nothing fake is wired to them. REC held at
 * power-on remains the platform's update-mode key.
 *
 * The DSP and sequencer are in zoomy_core.c (pure C, host-tested);
 * this file is the platform glue: input, screen, storage, MIDI. */
/* no <string.h> on the device toolchain: plat.h's world declares strcmp/memcpy */
#include "fastmath.h"
#include "zoomy_core.h"
#include "zoomy_core.c"
#include "zoomy_kits.h"

#define SET_MAGIC 0x5A4D3032u            /* "ZM02": + per-voice params (ZM01 loads as defaults) */
typedef struct {
    uint32_t magic;
    uint16_t bpm;
    uint16_t swing;
    uint8_t kit;                         /* kit index: 0..3 synth, 4..73 sample kits */
    int8_t preset;                       /* -1 = custom pattern */
    uint8_t sel_voice;
    uint8_t mode;                        /* 0 live, 1 grid */
    uint8_t rsv[2];
    uint16_t pattern[Z_NVOICE];
    int16_t sparams[Z_NVOICE][Z_PARAM_MAX];        /* synth shaping params */
    int16_t xparams[Z_NVOICE][Z_SAMPLE_PARAM_MAX]; /* sample shaping params */
} settings_t;
static settings_t set;
static uint8_t set_dirty;                /* changed since the last save: SAVE is lit */

static const char *const MODE_NAME[3] = {"LIVE", "GRID", "TWEAK"};
/* RT-223 amber backlit LCD: warm amber ground, black text/controls */
#define LCD_BG RGB(238, 178, 64)
#define LCD_CARD RGB(250, 206, 102)
#define LCD_INK RGB(26, 17, 2)
#define LCD_DIM RGB(110, 76, 20)
#define LCD_CELL RGB(214, 158, 54)
static const char *const BTN_NAME[NB] = {"FX", "SEL", "ENV", "LFO", "EDIT", "GLO", "HOME", "SAVE", "ARP", "SEQ",
                                         "PLAY", "REC", "OCT-", "OCT+"};
static const char *const ENC_NAME[NE] = {"SELECT", "ALGO", "PRESET", "K1", "K2", "K3", "K4"};
static const char *const KIT_NAME[Z_KIT_COUNT] = {"STUDIO", "ROCK", "ELECTRO", "JAZZ"};
/* kit index 0..3 synth, 4..73 sample factory kits (when loaded) */
static const char *kit_label(int index)
{
    if (index >= Z_KIT_COUNT && index - Z_KIT_COUNT < z_sample_kit_count())
        return Z_KIT70_NAMES[index - Z_KIT_COUNT];
    return KIT_NAME[index >= 0 && index < Z_KIT_COUNT ? index : 0];
}
/* short row labels in DISPLAY_ORDER (kick, snare, chat, ohat, toms...) */
static const char *const ROW_NAME[Z_NVOICE] = {"KCK", "SNR", "CHT", "OHT", "TM1",
                                               "TM2", "TM3", "CRSH", "RDE", "EXT"};
/* GM drum-map note per voice index (for MIDI out on pad hits) */
static const uint8_t VOICE_NOTE[Z_NVOICE] = {36, 50, 38, 48, 42, 45, 46, 49, 56, 51};

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

/* ------------------------------------------------------------- triggers --- */
/* pad hits from the main loop are queued and consumed at the top of the
 * next audio block, so z_trigger() itself only ever runs in the audio
 * interrupt (MIDI in is read there too). One slot per voice: a fast
 * retrigger before the block boundary keeps the latest velocity. */
static volatile uint8_t pend_mask;
static volatile float pend_vel[Z_NVOICE];
static volatile int last_voice = -1;     /* most recent trigger, for the screen/tests */
static float gain_now;

static void queue_trigger(int voice, float velocity)
{
    if (voice < 0 || voice >= Z_NVOICE)
        return;
    pend_vel[voice] = velocity;
    pend_mask |= (uint8_t)(1u << voice);
}

static void midi_in(void)                /* audio interrupt: packets that came in */
{
    uint32_t pkt;
    int port;
    while (plat_midi_in(&pkt, &port)) {
        uint32_t st = (pkt >> 8) & 0xFFu, d1 = (pkt >> 16) & 0x7Fu, d2 = pkt >> 24;
        if ((st & 0xF0u) == 0x90u && d2) {
            int voice = -1;
            if (d1 >= 53u && d1 <= 62u)           /* chromatic pad keyboard F3.. */
                voice = (int)d1 - 53;
            else switch (d1) {                    /* GM drum map subset */
            case 35: case 36: voice = Z_KICK; break;
            case 38: voice = Z_SNARE; break;
            case 39: voice = Z_EXTRA1; break;
            case 42: voice = Z_CLOSED_HAT; break;
            case 46: voice = Z_OPEN_HAT; break;
            case 45: voice = Z_TOM3; break;
            case 48: voice = Z_TOM2; break;
            case 50: voice = Z_TOM1; break;
            case 49: voice = Z_CRASH; break;
            case 51: voice = Z_RIDE; break;
            default: break;
            }
            if (voice >= 0) {
                z_trigger(voice, (float)d2 / 127.0f);
                last_voice = voice;
            }
        }
    }
}

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    uint32_t i;
    float gain = (float)master_q12 / 4096.0f * 8300000.0f;   /* MASTER, read once a block */
    int v;
    midi_in();
    if (pend_mask) {
        uint8_t m = pend_mask;
        pend_mask = 0;
        for (v = 0; v < Z_NVOICE; v++) {
            if (m & (1u << v)) {
                z_trigger(v, pend_vel[v]);
                last_voice = v;
            }
        }
    }
    for (i = 0; i < n; i++) {
        float s;
        gain_now += (gain - gain_now) * 0.004f;              /* ~5 ms: MASTER turns don't click */
        s = z_render_one() * gain_now;
        lr[2 * i] = (int32_t)s;
        lr[2 * i + 1] = (int32_t)s;
    }
}

void app_panic(void)
{
    z_set_playing(0);
    z_silence();
    pend_mask = 0;
    gain_now = 0.0f;
}

/* --------------------------------------------------------------- settings --- */
static struct {
    char msg[2][24];
    uint32_t msg_until;
    uint32_t keys, btn;
    uint8_t vel[NKEYS];
    int32_t last_key;
    uint8_t redraw;
    int32_t preset;                      /* -1 custom */
    uint8_t sel_voice;
    uint8_t mode;                        /* 0 live, 1 grid, 2 tweak */
    uint8_t param_page;                  /* TWEAK: page of 4 params shown */
    uint32_t tap_t[4];
    uint32_t tap_n;                      /* taps held in tap_t (ring) */
    uint32_t turned_at[NE];
} ui;

static void settings_defaults(void)
{
    int i;
    set.magic = SET_MAGIC;
    set.bpm = (uint16_t)Z_PRESET_BPM[0];
    set.swing = 0;
    set.kit = 0;
    set.preset = 0;
    set.sel_voice = Z_KICK;
    set.mode = 1;                        /* open on the grid: that is the instrument */
    for (i = 0; i < Z_NVOICE; i++)
        set.pattern[i] = Z_PRESET_MASKS[0][i];
    z_params_snapshot(set.sparams, set.xparams);   /* the core's defaults */
}

static void settings_load(void)
{
    if (plat_store_load(OBJ_SETTINGS, &set, sizeof set) != (int)sizeof set || set.magic != SET_MAGIC
        || set.bpm < Z_BPM_MIN || set.bpm > Z_BPM_MAX || set.kit > 73u
        || set.sel_voice >= Z_NVOICE || set.mode > 2u || set.swing > 50u
        || set.preset < -1 || set.preset >= (int)Z_PRESET_COUNT)
        settings_defaults();
}

static void settings_apply(void)         /* saved settings -> the core + UI */
{
    z_pattern_set(set.pattern);
    z_set_bpm(set.bpm);
    z_set_kit_index(set.kit);            /* bundle first (app_init): >=4 needs it */
    z_set_swing(set.swing);
    z_params_restore(set.sparams, set.xparams);
    ui.preset = set.preset;
    ui.sel_voice = set.sel_voice;
    ui.mode = set.mode;
    set_dirty = 0;
}

static void settings_grab_save(void)     /* core + UI -> the store, and save it */
{
    int i;
    set.magic = SET_MAGIC;
    set.bpm = (uint16_t)z_bpm();
    set.swing = (uint16_t)z_swing();
    set.kit = (uint8_t)z_kit_index();
    set.preset = (int8_t)ui.preset;
    set.sel_voice = ui.sel_voice;
    set.mode = ui.mode;
    for (i = 0; i < Z_NVOICE; i++)
        set.pattern[i] = z_pattern()[i];
    z_params_snapshot(set.sparams, set.xparams);
    if (plat_store_save(OBJ_SETTINGS, &set, sizeof set) == 0) {
        set_dirty = 0;
        app_say("SAVED", "");
    } else {
        app_say("SAVE", "FAILED");
    }
}

static int samp_attach_from_flash(void);   /* defined with the sample file, below */

void app_init(void)
{
#ifdef PLAT_HOST
    z_init(44100.0f, 0x5EEDu);
#else
    z_init(44117.65f, 0x5EEDu);          /* the FM-1's actual crystal rate */
#endif
    settings_load();
    samp_attach_from_flash();            /* before settings: kit >= 4 needs the bundle */
    settings_apply();
}

/* --------------------------------------------------------------------- UI --- */
static void text_cat(char *d, const char *s)
{
    while (*d)
        d++;
    while (*s)
        *d++ = *s++;
    *d = 0;
}

static void int_text(int32_t v, char *b)     /* signed, no padding */
{
    char t[12];
    int n = 0;
    uint32_t u = (uint32_t)(v < 0 ? -v : v);
    do
        t[n++] = (char)('0' + u % 10u);
    while ((u /= 10u) && n < 11);
    if (v < 0)
        *b++ = '-';
    while (n)
        *b++ = t[--n];
    *b = 0;
}

void app_say(const char *a, const char *b)
{
    uint32_t i;
    char t[64];
    for (i = 0; i < 23u && a && a[i]; i++)
        ui.msg[0][i] = a[i];
    ui.msg[0][i] = 0;
    for (i = 0; i < 23u && b && b[i]; i++)
        ui.msg[1][i] = b[i];
    ui.msg[1][i] = 0;
    ui.msg_until = plat_ms() + 1300u;
    ui.redraw = 1;
    if (ann_on()) {
        t[0] = 0;
        text_cat(t, "ZOOMY. ");
        text_cat(t, ui.msg[0]);
        if (ui.msg[1][0]) {
            text_cat(t, " ");
            text_cat(t, ui.msg[1]);
        }
        ann_say(t, 0, ANN_NOW);
    }
}

static void mark_custom(void)            /* the pattern no longer matches a preset */
{
    ui.preset = -1;
    set_dirty = 1;
    ui.redraw = 1;
}

static void pad_hit(int voice, float velocity)
{
    char t[12];
    queue_trigger(voice, velocity);
    last_voice = voice;
    ui.redraw = 1;
    /* out over USB-MIDI as the GM drum note, as the web pads send keys 0-9 */
    plat_midi_send(0x09u | 0x90u << 8 | (uint32_t)VOICE_NOTE[voice] << 16
                   | (uint32_t)(velocity * 127.0f) << 24, TO_USB | TO_BLE);
    (void)t;
}

static void rotate_bits(uint16_t *bits, int32_t detents)
{
    while (detents > 0) {
        *bits = (uint16_t)((*bits << 1) | (*bits >> 15));
        detents--;
    }
    while (detents < 0) {
        *bits = (uint16_t)((*bits >> 1) | (*bits << 15));
        detents++;
    }
}

/* HOME: tap tempo, as the web TEMPO button (windows of 2 s, averaged) */
static void tap_tempo(void)
{
    uint32_t now = plat_ms();
    uint32_t i, n = 0, oldest = 0, span;
    int32_t bpm;
    for (i = 0; i < 4u; i++) {
        if (ui.tap_t[i] && now - ui.tap_t[i] < 2000u) {
            n++;
            if (!oldest || ui.tap_t[i] < oldest)
                oldest = ui.tap_t[i];
        }
    }
    ui.tap_t[ui.tap_n & 3u] = now;
    ui.tap_n++;
    if (n < 1u || !oldest)
        return;                          /* need one earlier tap in the window */
    span = now - oldest;
    /* n intervals from oldest to now; 32-bit only (no __udivdi3 on
     * this CPU): 60000*4 fits easily, span >= 1 here */
    bpm = (int32_t)(60000u * n / (span + 1u));
    bpm = clampi(bpm, Z_BPM_MIN, Z_BPM_MAX);
    z_set_bpm(bpm);
    set_dirty = 1;
    ui.redraw = 1;
}

static void input(void)
{
    static const uint8_t WK[16] = PLAT_WHITE_KEYS;
    uint32_t keys, btn = plat_buttons(), k;
    int32_t e;
    touch_poll();
    keys = touch_keys();
    for (k = 0; k < NKEYS; k++) {
        uint32_t bit = 1u << k;
        if ((keys & bit) && !(ui.keys & bit)) {
            uint32_t v = touch_vel(k);
            ui.vel[k] = (uint8_t)v;
            ui.last_key = (int32_t)k;
            if (ui.mode != 1) {                          /* LIVE/TWEAK: first 10 keys are the pads */
                if (k < (uint32_t)Z_NVOICE)
                    pad_hit((int)k, (float)v / 127.0f);
            } else {                                   /* GRID: white keys toggle steps */
                int s;
                for (s = 0; s < 16; s++) {
                    if (WK[s] == k) {
                        int on;
                        z_toggle(ui.sel_voice, s);
                        on = (z_pattern()[ui.sel_voice] & (1u << s)) != 0;
                        mark_custom();
                        if (on)
                            pad_hit(ui.sel_voice, (float)v / 127.0f);
                        break;
                    }
                }
            }
        }
    }
    for (k = 0; k < NB; k++) {
        uint32_t bit = 1u << k;
        if (!(btn & bit) || (ui.btn & bit))
            continue;
        switch ((int)k) {
        case B_PLAY: {
            int on = !z_playing();
            z_set_playing(on);
            app_say(on ? "PLAYING" : "STOPPED", "");
            ui.redraw = 1;
            break;
        }
        case B_SEQ:
            ui.mode = (uint8_t)((ui.mode + 1u) % 3u);
            set_dirty = 1;
            app_say(MODE_NAME[ui.mode], "");
            ui.redraw = 1;
            break;
        case B_HOME:
            tap_tempo();
            app_say("TEMPO", "");
            break;
        case B_EDIT:
            z_randomize(plat_ms() ^ 0x9E3779B9u ^ (uint32_t)(z_current_step() + 1));
            mark_custom();
            app_say("RANDOM", "PATTERN");
            break;
        case B_GLO:
            z_clear();
            mark_custom();
            app_say("CLEARED", "");
            break;
        case B_SAVE:
            settings_grab_save();
            ui.redraw = 1;
            break;
        default:
            app_say("BUTTON", BTN_NAME[k]);
            break;
        }
    }
    for (k = 0; k < NE; k++) {
        char t[12];
        if ((e = plat_enc((int)k)) == 0)
            continue;
        ui.turned_at[k] = plat_ms();
        ui.redraw = 1;
        if (ui.mode == 2) {                              /* TWEAK: knobs drive the shown params */
            if (k == EN_K3) {                            /* voice */
                int v = (int)ui.sel_voice + (int)e;
                ui.sel_voice = (uint8_t)(((v % Z_NVOICE) + Z_NVOICE) % Z_NVOICE);
                ui.param_page = 0;
                set_dirty = 1;
                app_say("VOICE", Z_VOICE_NAMES[ui.sel_voice]);
            } else if (k == EN_K2) {                     /* page */
                int pages = (z_param_count(ui.sel_voice) + 3) / 4;
                int pg;
                if (pages < 1) pages = 1;
                pg = (int)ui.param_page + (int)e;
                ui.param_page = (uint8_t)(((pg % pages) + pages) % pages);
            } else if (k == EN_K4) {                     /* kit */
                int total = Z_KIT_COUNT + z_sample_kit_count();
                int next = z_kit_index() + (int)e;
                next = ((next % total) + total) % total;
                z_set_kit_index(next);
                set_dirty = 1;
            } else {                                     /* SELECT/ALGO/PRESET/K1 = the 4 params */
                int idx = (int)ui.param_page * 4 + (int)(k - EN_SELECT);
                if (idx >= 0 && idx < z_param_count(ui.sel_voice)) {
                    const z_param_def_t *d = z_param_def(ui.sel_voice, idx);
                    int step = (d->max - d->min > 60) ? 2 : 1;
                    int nv = clampi(z_param_get(ui.sel_voice, idx) + (int)e * step, d->min, d->max);
                    if (nv != z_param_get(ui.sel_voice, idx)) {
                        z_param_set(ui.sel_voice, idx, nv);
                        set_dirty = 1;
                        if (!z_playing())
                            queue_trigger(ui.sel_voice, 0.9f);
                    }
                }
            }
            continue;
        }
        switch ((int)k) {
        case EN_SELECT: {                              /* tempo */
            int bpm = clampi(z_bpm() + (int)e, Z_BPM_MIN, Z_BPM_MAX);
            z_set_bpm(bpm);
            set_dirty = 1;
            int_text(bpm, t);
            app_say("TEMPO", t);
            break;
        }
        case EN_ALGO: {                                /* preset */
            int cur = ui.preset < 0 ? (e > 0 ? -1 : 0) : ui.preset;
            int next = (int)(((cur + e) % (int)Z_PRESET_COUNT + (int)Z_PRESET_COUNT) % (int)Z_PRESET_COUNT);
            z_load_preset(next);
            ui.preset = next;
            set_dirty = 1;
            app_say("PATTERN", Z_PRESET_NAMES[next]);
            break;
        }
        case EN_PRESET: {                              /* synth kits, then sample kits */
            int total = Z_KIT_COUNT + z_sample_kit_count();
            int next = z_kit_index() + (int)e;
            next = ((next % total) + total) % total;
            z_set_kit_index(next);
            set_dirty = 1;
            app_say("KIT", kit_label(next));
            ui.redraw = 1;
            break;
        }
        case EN_K1: {                                  /* selected voice */
            int v = (int)ui.sel_voice + (int)e;
            v = ((v % Z_NVOICE) + Z_NVOICE) % Z_NVOICE;
            ui.sel_voice = (uint8_t)v;
            set_dirty = 1;
            app_say("VOICE", Z_VOICE_NAMES[v]);
            break;
        }
        case EN_K2: {                                  /* swing */
            int sw = clampi(z_swing() + (int)e * 5, 0, 50);
            z_set_swing(sw);
            set_dirty = 1;
            int_text(sw, t);
            app_say("SWING", t);
            break;
        }
        case EN_K3: {                                  /* rotate selected voice */
            uint16_t bits[Z_NVOICE];
            memcpy(bits, z_pattern(), sizeof bits);
            rotate_bits(&bits[ui.sel_voice], e);
            z_pattern_set(bits);
            mark_custom();
            app_say("SHIFT", Z_VOICE_NAMES[ui.sel_voice]);
            break;
        }
        case EN_K4: {                                  /* rotate everything */
            uint16_t bits[Z_NVOICE];
            int i;
            memcpy(bits, z_pattern(), sizeof bits);
            for (i = 0; i < Z_NVOICE; i++)
                rotate_bits(&bits[i], e);
            z_pattern_set(bits);
            mark_custom();
            app_say("SHIFT", "ALL");
            break;
        }
        default: {
            int_text(e, t);
            app_say(ENC_NAME[k], t);
            break;
        }
        }
    }
    if (keys != ui.keys || btn != ui.btn)
        ui.redraw = 1;
    ui.keys = keys;
    ui.btn = btn;
    plat_glow(1);
    {
        uint32_t led_keys = keys;
        int s;
        if (ui.mode == 1) {                            /* light the selected voice's steps */
            led_keys = 0;
            for (s = 0; s < 16; s++)
                if (z_pattern()[ui.sel_voice] & (1u << s))
                    led_keys |= 1u << WK[s];
            led_keys |= keys & (1u << 26);             /* keep the last key lit too */
        }
        plat_leds(btn | (set_dirty ? 1u << B_SAVE : 0u) | (z_playing() ? 1u << B_PLAY : 0u), led_keys);
    }
}

void app_input_only(void) { input(); }

static void speak(void)
{
    char t[128], n[16];
    if (ann_on() && ann_where()) {
        t[0] = 0;
        text_cat(t, "ZOOMY. TEMPO ");
        int_text(z_bpm(), n);
        text_cat(t, n);
        text_cat(t, ". PATTERN ");
        text_cat(t, ui.preset >= 0 ? Z_PRESET_NAMES[ui.preset] : "CUSTOM");
        text_cat(t, ". KIT ");
        text_cat(t, kit_label(z_kit_index()));
        text_cat(t, ". ");
        text_cat(t, MODE_NAME[ui.mode]);
        text_cat(t, ". VOICE ");
        text_cat(t, Z_VOICE_NAMES[ui.sel_voice]);
        text_cat(t, ". ");
        text_cat(t, z_playing() ? "PLAYING" : "STOPPED");
        ann_say(t, 0, ANN_NOW);
    }
    ann_tick(plat_ms());
}

static void draw(void)
{
    char t[24];
    int32_t row, s, step = z_current_step();
    uint32_t now = plat_ms(), pct = plat_master() * 100u / 4096u;
    /* header: name + message, pattern, big tempo */
    cv_begin(240, 36, LCD_BG);
    if (now < ui.msg_until) {
        int32_t x = cv_text(8, 6, &FONT_B, ui.msg[0], LCD_INK);
        cv_text(x + 8, 6, &FONT_B, ui.msg[1], LCD_INK);
    } else {
        int32_t x = cv_text(8, 6, &FONT_B, APP_NAME, LCD_INK);
        x = cv_text(x + 8, 4, &FONT_XS, MODE_NAME[ui.mode], LCD_DIM);
        (void)x;
        if (z_playing() && step >= 0) {
            int_text(step / 4 + 1, t);
            cv_text(8, 22, &FONT_XS, "BEAT ", LCD_DIM);
            cv_text(40, 22, &FONT_XS, t, LCD_INK);
        }
        cv_text(120, 22, &FONT_XS, "PATTERN", LCD_DIM);
        cv_text(168, 22, &FONT_XS, ui.preset >= 0 ? Z_PRESET_NAMES[ui.preset] : "CUSTOM", LCD_INK);
    }
    int_text(z_bpm(), t);
    {
        int32_t x = 232 - text_w(&FONT_B, t);
        cv_text(x, 4, &FONT_B, t, LCD_INK);
        cv_text(x - 34, 22, &FONT_XS, "BPM", LCD_DIM);
    }
    cv_blit(0, 0);
    if (ui.mode == 2) {
        int v = ui.sel_voice;
        int cnt = z_param_count(v);
        int pages = (cnt + 3) / 4;
        int j;
        static const char *const ENC_LAB[4] = {"SELECT", "ALGO", "PRESET", "K1"};
        if (pages < 1) pages = 1;
        if (ui.param_page >= pages) ui.param_page = (uint8_t)(pages - 1);
        cv_begin(240, 156, LCD_BG);
        cv_text(6, 4, &FONT_B, Z_VOICE_NAMES[v], LCD_INK);
        {
            char hdr[24] = "";
            text_cat(hdr, z_voice_is_sample(v) ? "SAMPLE" : "SYNTH");
            text_cat(hdr, " ");
            int_text((int32_t)ui.param_page + 1, t);
            text_cat(hdr, t);
            text_cat(hdr, "/");
            int_text(pages, t);
            text_cat(hdr, t);
            cv_text(234 - text_w(&FONT_XS, hdr), 8, &FONT_XS, hdr, LCD_DIM);
        }
        for (j = 0; j < 4; j++) {
            int idx = (int)ui.param_page * 4 + j;
            int32_t x = 6 + (j % 2) * 116, y = 26 + (j / 2) * 62;
            cv_rect(x, y, 112, 54, LCD_INK);
            cv_rect(x + 1, y + 1, 110, 52, LCD_CARD);
            cv_text(x + 6, y + 38, &FONT_XS, ENC_LAB[j], LCD_DIM);
            if (idx < cnt) {
                const z_param_def_t *d = z_param_def(v, idx);
                int val = z_param_get(v, idx);
                int32_t bw = (int32_t)(100 * (val - d->min) / (d->max - d->min));
                cv_text(x + 6, y + 4, &FONT_XS, d->name, LCD_DIM);
                int_text(val, t);
                cv_text(x + 106 - text_w(&FONT_B, t), y + 2, &FONT_B, t, LCD_INK);
                cv_rect(x + 6, y + 26, 100, 6, LCD_CELL);
                if (bw > 0) cv_rect(x + 6, y + 26, bw, 6, LCD_INK);
            } else {
                cv_text(x + 6, y + 4, &FONT_XS, "--", LCD_DIM);
            }
        }
        cv_blit(0, 40);
    } else {
    /* the step grid: 10 rows (musical order) x 16 steps */
    cv_begin(240, 156, LCD_BG);
    for (row = 0; row < Z_NVOICE; row++) {
        int v = Z_DISPLAY_ORDER[row];
        int32_t y = 4 + row * 15;
        int sel = (v == ui.sel_voice);
        char lab[8];
        lab[0] = (char)('0' + Z_VOICE_PAD[v]);
        lab[1] = ' ';
        lab[2] = 0;
        text_cat(lab, ROW_NAME[row]);
        cv_text(4, y + 2, &FONT_XS, lab, sel ? LCD_INK : LCD_DIM);
        for (s = 0; s < 16; s++) {
            int32_t x = 52 + s * 11;
            int on = (z_pattern()[v] & (1u << s)) != 0;
            int cur = z_playing() && s == step;
            if (cur)
                cv_rect(x - 1, y - 1, 10, 12, LCD_INK);
            cv_rect(x, y, 8, 10, on ? LCD_INK : LCD_CELL);
            if (s % 4 == 0 && !on)
                cv_rect(x, y, 8, 2, LCD_DIM);
        }
    }
    cv_blit(0, 40);
    }
    /* footer: kit, swing, selection, volume, hints */
    cv_begin(240, 44, LCD_BG);
    cv_text(4, 2, &FONT_XS, "KIT", LCD_DIM);
    cv_text(28, 2, &FONT_XS, kit_label(z_kit_index()), LCD_INK);
    cv_text(96, 2, &FONT_XS, "SWING", LCD_DIM);
    int_text(z_swing(), t);
    text_cat(t, "%");
    cv_text(132, 2, &FONT_XS, t, LCD_INK);
    cv_text(4, 16, &FONT_XS, "VOICE", LCD_DIM);
    cv_text(40, 16, &FONT_XS, Z_VOICE_NAMES[ui.sel_voice], LCD_INK);
    cv_text(150, 16, &FONT_XS, "VOL", LCD_DIM);
    int_text((int32_t)pct, t);
    text_cat(t, "%");
    cv_text(180, 16, &FONT_XS, t, LCD_INK);
    cv_text(4, 32, &FONT_XS,
            ui.mode == 2 ? "K2=PAGE K3=VOICE K4=KIT" : ui.mode ? "KEYS=STEPS  K1=VOICE" : "KEYS=PADS  SEQ=GRID",
            LCD_INK);
    cv_blit(0, 196);
}


void app_ui_init(void)
{
    touch_on(1);                             /* velocity and pressure: the pads' readings on */
    lcd_fill(0, 0, 240, 240, C_BLACK);
    ui.redraw = 1;
}

void app_frame(void)
{
    static int32_t last_step = -2;
    uint32_t now = plat_ms();
    int32_t step;
    input();
    speak();
    step = z_current_step();
    if (step != last_step) {
        last_step = step;
        ui.redraw = 1;
    }
    if (ui.msg_until && now >= ui.msg_until) {
        ui.msg_until = 0;
        ui.redraw = 1;
    }
    (void)now;
    if (ui.redraw) {
        ui.redraw = 0;
        draw();
    }
}

/* ------------------------------------------------------- sample file --- */
/* The ZYS2 bundle (tools/pack_samples.py) in the data area: header
 * sector at 0x97000, bundle bytes at 0x98000 (278528 max, ending
 * before the panel store at 0xDC000). It arrives over the companion
 * services (web companion page or fm1_companion.py put) while the
 * sequencer is stopped; the header is erased at begin and rewritten
 * last at commit, after a read-back CRC check, so a cut transfer
 * leaves no bundle (synth kits) rather than a torn one. */
#define SAMP_HDR_OFF 0x97000u
#define SAMP_DATA_OFF 0x98000u
#define SAMP_CAP 278528u
#define SAMP_MAGIC 0x5A595332u           /* "ZYS2" */
typedef struct {
    uint32_t magic, len, crc, seq, inv_magic;
} samp_hdr_t;
static uint8_t samp_present;
static uint32_t samp_len;
static uint32_t wr_size, wr_next_sector;
static int wr_kit_before = -1;

static int samp_attach_from_flash(void)
{
    const uint8_t *hp = plat_data(SAMP_HDR_OFF);
    samp_hdr_t h;
    samp_present = 0;
    samp_len = 0;
    if (!hp)
        return 0;
    memcpy(&h, hp, sizeof h);
    if (h.magic != SAMP_MAGIC || h.inv_magic != ~SAMP_MAGIC
        || h.len < 32u || h.len > SAMP_CAP)
        return 0;
    {
        const uint8_t *d = plat_data(SAMP_DATA_OFF);
        if (d && z_attach_samples(d, h.len)) {
            samp_present = 1;
            samp_len = h.len;
            return 1;
        }
    }
    return 0;
}

uint32_t app_file_count(void) { return 1; }

int app_file(uint32_t i, plat_file_info_t *f)
{
    if (i != 0)
        return -1;
    f->name = "samples";
    f->kind = PLAT_FK_SAMPLE;
    f->flags = PLAT_FF_READ | PLAT_FF_WRITE | PLAT_FF_DELETE;
    f->size = samp_present ? samp_len : 0u;
    f->room = SAMP_CAP;
    return 0;
}

int app_file_read(uint32_t i, uint32_t off, void *dst, uint32_t n)
{
    const uint8_t *src;
    if (i != 0 || !samp_present || off > samp_len || n > samp_len - off)
        return -1;
    src = plat_data(SAMP_DATA_OFF + off);
    if (!src)
        return -1;
    memcpy(dst, src, n);
    return 0;
}

int app_file_begin(uint32_t i, uint32_t size)
{
    if (i != 0 || size < 32u || size > SAMP_CAP)
        return -1;
    wr_kit_before = z_kit_index();
    z_silence();                         /* sounding samples read flash we are about to erase */
    samp_present = 0;
    samp_len = 0;
    z_attach_samples(0, 0);
    if (wr_kit_before >= Z_KIT_COUNT)
        z_set_kit_index(0);              /* synth while the bundle is in flight */
    if (plat_data_erase(SAMP_HDR_OFF))
        return -1;                       /* old bundle invalid from here on */
    wr_size = size;
    wr_next_sector = SAMP_DATA_OFF;
    return 0;
}

int app_file_write(uint32_t i, uint32_t off, const uint8_t *src, uint32_t n)
{
    if (i != 0 || off > wr_size || n > wr_size - off)
        return -1;
    while (n) {
        uint32_t addr = SAMP_DATA_OFF + off;
        uint32_t sector = addr & ~0xFFFu;
        uint32_t chunk = 0x1000u - (addr & 0xFFFu);
        if (chunk > n)
            chunk = n;
        while (wr_next_sector <= sector) {
            if (plat_data_erase(wr_next_sector))
                return -1;
            wr_next_sector += 0x1000u;
        }
        if (plat_data_write(addr, src, chunk))
            return -1;
        off += chunk;
        src += chunk;
        n -= chunk;
    }
    return 0;
}

int app_file_commit(uint32_t i, uint32_t size, uint32_t crc)
{
    const uint8_t *d, *hp;
    samp_hdr_t h;
    if (i != 0 || size != wr_size)
        return -1;
    d = plat_data(SAMP_DATA_OFF);
    if (!d)
        return -1;
    if (z_crc32(d, size) != crc)
        return -2;                       /* CRC mismatch: send it again */
    memset(&h, 0, sizeof h);
    h.magic = SAMP_MAGIC;
    h.len = size;
    h.crc = crc;
    h.seq = 1;
    hp = plat_data(SAMP_HDR_OFF);
    if (hp) {
        samp_hdr_t old;
        memcpy(&old, hp, sizeof old);
        if (old.magic == SAMP_MAGIC && old.inv_magic == ~SAMP_MAGIC)
            h.seq = old.seq + 1u;
    }
    h.inv_magic = ~SAMP_MAGIC;
    if (plat_data_write(SAMP_HDR_OFF, &h, sizeof h))
        return -1;
    if (samp_attach_from_flash()) {
        app_say("SAMPLES", "LOADED");
        if (wr_kit_before >= Z_KIT_COUNT)
            z_set_kit_index(wr_kit_before);
    } else {
        app_say("SAMPLES", "BAD BUNDLE");
    }
    ui.redraw = 1;
    return 0;
}

int app_file_delete(uint32_t i)
{
    if (i != 0)
        return -1;
    if (plat_data_erase(SAMP_HDR_OFF))
        return -1;
    samp_present = 0;
    samp_len = 0;
    z_attach_samples(0, 0);
    z_silence();
    if (z_kit_index() >= Z_KIT_COUNT)
        z_set_kit_index(0);
    app_say("SAMPLES", "CLEARED");
    return 0;
}

/* ------------------------------------------------------------ companion --- */
int app_file_busy(void) { return z_playing(); }   /* a file may come at any time: refuse while playing */
void app_file_changed(uint32_t obj)
{
    if (obj != OBJ_SETTINGS)
        return;
    settings_load();
    settings_apply();
    ui.redraw = 1;
}

#ifdef PLAT_HOST
int app_expect(const char *what, int *got)
{
    if (!strcmp(what, "bpm"))
        *got = z_bpm();
    else if (!strcmp(what, "playing"))
        *got = z_playing();
    else if (!strcmp(what, "step"))
        *got = z_current_step();
    else if (!strcmp(what, "kit"))
        *got = z_kit();
    else if (!strcmp(what, "voice"))
        *got = ui.sel_voice;
    else if (!strcmp(what, "preset"))
        *got = ui.preset;
    else if (!strcmp(what, "mode"))
        *got = ui.mode;
    else if (!strcmp(what, "swing"))
        *got = z_swing();
    else if (!strcmp(what, "lastvoice"))
        *got = last_voice;
    else if (!strcmp(what, "samples"))
        *got = samp_present;
    else if (!strcmp(what, "kitidx"))
        *got = z_kit_index();
    else if (!strcmp(what, "param0"))
        *got = z_param_get(ui.sel_voice, 0);
    else if (!strcmp(what, "parampages"))
        *got = (z_param_count(ui.sel_voice) + 3) / 4;
    else if (!strcmp(what, "dirty"))
        *got = set_dirty;
    else if (!strcmp(what, "selbit0"))       /* step 0 of the selected voice */
        *got = (z_pattern()[ui.sel_voice] & 1u) != 0;
    else
        return 0;
    return 1;
}
#endif
