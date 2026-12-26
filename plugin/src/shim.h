/* SPDX-License-Identifier: MPL-2.0
 * The firmware (generated/hive.c: the emulator's build of it, as C) with every call guarded: a fault inside it stops that
 * copy, silent, and never the program it runs in. */
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct hive_copy hive_t;
hive_t *hive_new(void);                          /* made, not started: give it its saved objects, then hive_boot */
void hive_free(hive_t *);
int hive_dead(const hive_t *);
void hive_boot(hive_t *);
void hive_render(hive_t *, uint32_t n, float *l, float *r);        /* n <= 1024, at 44,117.647 Hz */
void hive_midi(hive_t *, uint32_t st, uint32_t d1, uint32_t d2);
void hive_buttons(hive_t *, uint32_t mask);
void hive_key(hive_t *, uint32_t key, uint32_t vel, uint32_t press);     /* vel 0 up; press 0 .. 1000 */
void hive_encoder(hive_t *, int role, int detents);
void hive_master(hive_t *, uint32_t v);          /* 0 .. 4096 */
void hive_reader(hive_t *, int on);
uint32_t hive_sysex(hive_t *, const uint8_t *in, uint32_t n, uint8_t *out, uint32_t max);   /* -> the answer's length */
uint32_t hive_said(hive_t *, uint8_t *out, uint32_t max);
typedef struct { uint32_t lit, dim, lit_keys, dim_keys, blits, writes; int page; } hive_panel_t;
void hive_panel(hive_t *, hive_panel_t *);
void hive_screen(hive_t *, uint16_t *rgb565);    /* 240 x 240, high byte first */
uint32_t hive_objects(hive_t *);
int hive_object(hive_t *, uint32_t o, uint8_t *out, uint32_t max);       /* -> its length, -1 none */
void hive_set_object(hive_t *, uint32_t o, const uint8_t *in, uint32_t n);
#ifdef __cplusplus
}
#endif
