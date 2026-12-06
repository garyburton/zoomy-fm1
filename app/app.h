/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 the Zoomy FM-1 contributors */
/* Zoomy for the M-VAVE FM-1: a port of the Zoomy web app
 * (../zoomy, a Zoom RhythmTrak RT-223 recreation) to fm1-base.
 * This header is the app's half of the contract with the platform
 * (device/unity.c, host/plat_host.c), as in the fm1-base template. */
#pragma once
#include <stdint.h>
#include "plat.h"

#define APP_NAME "ZOOMY"
#define APP_SPLASH_RGB RGB(232, 170, 40)  /* RT-223 amber */
#define APP_BLOCK 256u                   /* frames per audio block: 5.8 ms at 44.1 kHz */
#define APP_TOUCH                        /* velocity + pressure from the keys (lib/touch.h):
                                            the RT-223's pads are velocity-sensitive too */

/* the store: the app's objects and the panel calibration (the platform's),
 * and their flash offsets. No Bluetooth in v1, so no OBJ_BLE. */
enum { OBJ_SETTINGS, OBJ_PANEL, OBJ_NOBJ };
#define APP_STORE_MAP {0xFC000u, 0xDC000u}

/* the computer may keep the settings as a file (fm1.toml companion = true) */
#define APP_FILE_OBJS {{OBJ_SETTINGS, PLAT_FK_SETTINGS, PLAT_FF_READ | PLAT_FF_WRITE, "settings"}}
int app_file_busy(void);                 /* 1: no file written now (playing) */

/* the app's own companion file (fm1.toml companion = true): the ZYS2
 * sample bundle (tools/pack_samples.py), kept in the data area at
 * 0x97000 (header sector) + 0x98000 (bundle, 278528 bytes max) */
#define APP_FILES
uint32_t app_file_count(void);
int app_file(uint32_t i, plat_file_info_t *f);
int app_file_read(uint32_t i, uint32_t off, void *dst, uint32_t n);
int app_file_begin(uint32_t i, uint32_t size);
int app_file_write(uint32_t i, uint32_t off, const uint8_t *src, uint32_t n);
int app_file_commit(uint32_t i, uint32_t size, uint32_t crc);
int app_file_delete(uint32_t i);
void app_file_changed(uint32_t obj);     /* the computer wrote obj: load it again */

/* the contract: the platform calls these */
void app_init(void);                     /* boot: the engine, then saved settings (or defaults) */
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12);   /* audio interrupt */
void app_panic(void);                    /* silence now (before an update rewrites the flash) */
void app_ui_init(void);                  /* the first screen, after the splash */
void app_frame(void);                    /* the UI: input and a redraw, about 60 times a second */
void app_input_only(void);               /* between frames: input only */
void app_say(const char *a, const char *b);   /* a short message on screen and to a screen reader */

/* the host simulator's checks (host/plat_host.c "expect") */
#define APP_HOST_EXPECT
int app_expect(const char *what, int *got);
