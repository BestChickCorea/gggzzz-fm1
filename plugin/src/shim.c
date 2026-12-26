/* SPDX-License-Identifier: MPL-2.0 */
#include "shim.h"
#include "hive.h"
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>

#ifdef _MSC_VER
#define TLS __declspec(thread)
#else
#define TLS __thread
#endif
#ifdef _WIN32
#define JUMP(b) setjmp(b)
#define LEAP(b) longjmp(b, 1)
#else
#define JUMP(b) _setjmp(b)                       /* (no signal mask: no system call) */
#define LEAP(b) _longjmp(b, 1)
#endif

struct hive_copy { w2c_hive w; int dead; };
static TLS jmp_buf *back;                        /* where a fault in this thread's call goes */

void hive_trap(wasm_rt_trap_t code)              /* (WASM_RT_TRAP_HANDLER) */
{
    (void)code;
    if (back)
        LEAP(*back);
    abort();
}
#define CALL(h, what) do { jmp_buf here, *was = back; if ((h)->dead) break; back = &here; \
        if (!JUMP(here)) { what; } else (h)->dead = 1; back = was; } while (0)

/* what the firmware's C library imports: no files, no environment, no clock */
#define WASI struct w2c_wasi__snapshot__preview1 *
u32 w2c_wasi__snapshot__preview1_environ_get(WASI s, u32 a, u32 b) { (void)s, (void)a, (void)b; return 0; }
u32 w2c_wasi__snapshot__preview1_environ_sizes_get(WASI s, u32 a, u32 b) { (void)s, (void)a, (void)b; return 0; }
u32 w2c_wasi__snapshot__preview1_clock_time_get(WASI s, u32 a, u64 b, u32 c) { (void)s, (void)a, (void)b, (void)c; return 0; }
u32 w2c_wasi__snapshot__preview1_fd_close(WASI s, u32 a) { (void)s, (void)a; return 0; }
u32 w2c_wasi__snapshot__preview1_fd_fdstat_get(WASI s, u32 a, u32 b) { (void)s, (void)a, (void)b; return 8; }
u32 w2c_wasi__snapshot__preview1_fd_seek(WASI s, u32 a, u64 b, u32 c, u32 d) { (void)s, (void)a, (void)b, (void)c, (void)d; return 8; }
u32 w2c_wasi__snapshot__preview1_fd_write(WASI s, u32 a, u32 b, u32 c, u32 d) { (void)s, (void)a, (void)b, (void)c, (void)d; return 8; }
void w2c_wasi__snapshot__preview1_proc_exit(WASI s, u32 a) { (void)s, (void)a; hive_trap(WASM_RT_TRAP_UNREACHABLE); }

/* n bytes of its memory from at, or none */
static uint8_t *mem(hive_t *h, uint32_t at, uint32_t n)
{
    return (uint64_t)at + n <= h->w.w2c_memory.size ? h->w.w2c_memory.data + at : 0;
}
static void take(hive_t *h, void *out, uint32_t at, uint32_t n)
{
    const uint8_t *p = mem(h, at, n);
    if (p)
        memcpy(out, p, n);
}

hive_t *hive_new(void)
{
    hive_t *h = (hive_t *)calloc(1, sizeof *h);
    if (!h)
        return 0;
    if (!wasm_rt_is_initialized())
        wasm_rt_init();
    CALL(h, wasm2c_hive_instantiate(&h->w, 0); w2c_hive_0x5Finitialize(&h->w));
    return h;
}
void hive_free(hive_t *h) { if (h) { wasm2c_hive_free(&h->w); free(h); } }
int hive_dead(const hive_t *h) { return h->dead; }
void hive_boot(hive_t *h) { CALL(h, w2c_hive_web_boot(&h->w)); }
void hive_render(hive_t *h, uint32_t n, float *l, float *r)
{
    volatile int done = 0;
    CALL(h, w2c_hive_web_render(&h->w, n); take(h, l, w2c_hive_web_out_l(&h->w), n * 4u); take(h, r, w2c_hive_web_out_r(&h->w), n * 4u);
         w2c_hive_web_out_clear(&h->w); done = 1);
    if (!done)
        memset(l, 0, n * 4u), memset(r, 0, n * 4u);
}
void hive_midi(hive_t *h, uint32_t st, uint32_t d1, uint32_t d2)
{
    const uint32_t cin = st >= 0xF0u ? 0xFu : st >> 4;
    CALL(h, w2c_hive_web_midi_in(&h->w, 0, cin | st << 8 | d1 << 16 | d2 << 24));
}
void hive_buttons(hive_t *h, uint32_t m) { CALL(h, w2c_hive_web_buttons(&h->w, m)); }
void hive_key(hive_t *h, uint32_t k, uint32_t v, uint32_t p) { CALL(h, w2c_hive_web_key(&h->w, k, v, p)); }
void hive_encoder(hive_t *h, int role, int n) { CALL(h, w2c_hive_web_enc(&h->w, (u32)role, (u32)n)); }
void hive_master(hive_t *h, uint32_t v) { CALL(h, w2c_hive_web_master(&h->w, v)); }
void hive_reader(hive_t *h, int on) { CALL(h, w2c_hive_web_reader(&h->w, (u32)on)); }
uint32_t hive_sysex(hive_t *h, const uint8_t *in, uint32_t n, uint8_t *out, uint32_t max)
{
    volatile uint32_t got = 0;
    CALL(h, uint8_t *p = mem(h, w2c_hive_web_sx_in_buf(&h->w), n); if (p && n <= w2c_hive_web_sx_in_max(&h->w)) {
             uint32_t len; memcpy(p, in, n); (void)w2c_hive_web_sx_in(&h->w, n); len = w2c_hive_web_sx_out_len(&h->w);
             if (len <= max) { take(h, out, w2c_hive_web_sx_out_buf(&h->w), len); got = len; }
             w2c_hive_web_sx_out_clear(&h->w); });
    return got;
}
uint32_t hive_said(hive_t *h, uint8_t *out, uint32_t max)
{
    volatile uint32_t got = 0;
    CALL(h, uint32_t len = w2c_hive_web_said_len(&h->w); if (len) {
             if (len <= max) { take(h, out, w2c_hive_web_said_buf(&h->w), len); got = len; }
             w2c_hive_web_said_clear(&h->w); });
    return got;
}
void hive_panel(hive_t *h, hive_panel_t *p)
{
    memset(p, 0, sizeof *p);
    CALL(h, p->lit = w2c_hive_web_lit_buttons(&h->w); p->dim = w2c_hive_web_dim_buttons(&h->w);
         p->lit_keys = w2c_hive_web_lit_keys(&h->w); p->dim_keys = w2c_hive_web_dim_keys(&h->w);
         p->blits = w2c_hive_web_blits(&h->w); p->writes = w2c_hive_web_store_writes(&h->w); p->page = (int)w2c_hive_gz_page(&h->w));
}
void hive_screen(hive_t *h, uint16_t *s) { CALL(h, take(h, s, w2c_hive_web_fb(&h->w), 240u * 240u * 2u)); }
uint32_t hive_objects(hive_t *h) { volatile uint32_t n = 0; CALL(h, n = w2c_hive_web_nobj(&h->w)); return n; }
int hive_object(hive_t *h, uint32_t o, uint8_t *out, uint32_t max)
{
    volatile int got = -1;
    CALL(h, int n = (int)w2c_hive_web_store_len(&h->w, o); if (n >= 0 && (uint32_t)n <= max) { take(h, out, w2c_hive_web_store(&h->w, o), (uint32_t)n); got = n; });
    return got;
}
void hive_set_object(hive_t *h, uint32_t o, const uint8_t *in, uint32_t n)
{
    CALL(h, if (o < w2c_hive_web_nobj(&h->w) && n <= w2c_hive_web_store_max(&h->w)) {
             uint8_t *p = mem(h, w2c_hive_web_store(&h->w, o), n); if (p) { memcpy(p, in, n); w2c_hive_web_store_set_len(&h->w, o, n); } });
}
