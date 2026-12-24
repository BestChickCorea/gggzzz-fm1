/* SPDX-License-Identifier: MPL-2.0 */
/* Hivegrind FM1: the app's half of the contract with fm1-base (base/include/plat.h, device/unity.c, host/plat_host.c). */
#pragma once
#include <stdint.h>
#include "plat.h"

#define APP_NAME "HIVEGRIND FM1"           /* (capitals: the big face has no others) */
#ifndef APP_VERSION                      /* a release build passes its own (base/tools/build.py --release X.Y) */
#define APP_VERSION "0.25-dev"
#endif
#define APP_SPLASH_RGB RGB(255, 170, 40)
#define APP_BLOCK 128u                   /* frames per audio block, 2.9 ms: DRONE_BLOCK */
#define APP_TOUCH                        /* pressure from the keys (lib/touch.h) */
#define APP_TICK                         /* app_tick, 1 kHz: the control step */
#define APP_SYSEX                        /* app_sysex: the page and the MCP server (remote.inc) */
#define APP_OVERLOAD                     /* app_overload: the render ran over 90 % */

/* the store: the scenes, the settings, the panel's calibration, in flash (each a pair of sectors) */
enum { OBJ_SCENES, OBJ_SETTINGS, OBJ_PANEL, OBJ_PROGS, OBJ_NOBJ };     /* (their numbers are in their records: new ones go last) */
#define APP_STORE_MAP {0xD0000u, 0xD2000u, 0xDC000u, 0xD4000u}

/* backup and restore over USB: the scenes and the settings, not the panel's calibration (the unit's own) */
#define APP_BACKUP_OBJS {OBJ_SCENES, OBJ_SETTINGS, OBJ_PROGS}
#define APP_BACKUP_MAGIC 0x315A5A42u     /* "BZZ1", little-endian */
#define APP_BACKUP_VERSION 5u             /* 2: movement in each scene; 3: the reverb; 4: the progressions; 5: the strikes */
#define APP_BACKUP_VERSION_MIN 1u         /* a backup from 0.1 or 0.2 restores too: storage_load reads its scenes */
#define APP_BACKUP_WHAT "replaces all 8 scenes"
int app_backup_playing(void);
void app_backup_flush(void);
void app_backup_hold(int on);
void app_backup_restored(void);

/* the contract: the platform calls these */
void app_init(void);
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12);
void app_tick(void);
void app_panic(void);
void app_ui_init(void);
void app_frame(void);
void app_input_only(void);
void app_say(const char *a, const char *b);
void app_overload(void);
int app_sysex(const uint8_t *p, uint32_t n);

/* the host simulator's checks (host/plat_host.c "expect") */
#define APP_HOST_EXPECT
int app_expect(const char *what, int *got);
