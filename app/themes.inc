/* SPDX-License-Identifier: MPL-2.0 */
/* The screen's colours, SETUP > COLOR. The first six are Subtract 101's (its GLO > THEME), by the same author, with
 * their greys lightened for this screen's small print; HIVE is this firmware's own, and its web pages'. The base's
 * palette (C_LINE .. C_HI) is set from here too, so its own messages follow. Part of app.c, before screen.inc.
 * What each must keep to is checked by the simulator: app_expect "colors_ok". */
typedef struct {
    const char *name;
    uint16_t bg, line, dim, gray, amb, hi;       /* background; card; marks and bars; labels; the accent; values */
    uint16_t fg, quiet;                          /* what is being touched; there, but not what you're looking at */
} theme_t;
static const theme_t THEMES[] = {
    {"AMBER", RGB(0, 0, 0), RGB(34, 34, 40), RGB(74, 74, 82), RGB(178, 178, 188), RGB(232, 136, 30), RGB(255, 184, 70), RGB(255, 255, 255), RGB(150, 150, 160)},
    {"HIGH CONTRAST", RGB(0, 0, 0), RGB(40, 40, 40), RGB(120, 120, 120), RGB(240, 240, 240), RGB(255, 220, 0), RGB(255, 255, 60), RGB(255, 255, 255), RGB(200, 200, 200)},
    {"GRUVBOX", RGB(29, 32, 33), RGB(60, 56, 54), RGB(102, 92, 84), RGB(213, 196, 161), RGB(254, 128, 25), RGB(250, 189, 47), RGB(251, 241, 199), RGB(182, 166, 140)},
    {"NORD", RGB(46, 52, 64), RGB(59, 66, 82), RGB(94, 106, 128), RGB(204, 212, 226), RGB(150, 185, 220), RGB(136, 192, 208), RGB(244, 247, 252), RGB(172, 182, 200)},
    {"SOLARIZED", RGB(0, 43, 54), RGB(7, 54, 66), RGB(88, 110, 117), RGB(178, 192, 192), RGB(242, 128, 70), RGB(230, 180, 30), RGB(253, 246, 227), RGB(147, 163, 163)},
    {"PHOSPHOR", RGB(0, 0, 0), RGB(30, 40, 34), RGB(66, 86, 72), RGB(170, 192, 176), RGB(80, 220, 120), RGB(150, 255, 175), RGB(235, 255, 240), RGB(136, 158, 143)},
    {"HIVE", RGB(12, 11, 6), RGB(44, 40, 22), RGB(92, 84, 48), RGB(204, 196, 160), RGB(255, 212, 20), RGB(255, 238, 120), RGB(255, 253, 240), RGB(160, 152, 116)},
};
#define NTHEMES (sizeof THEMES / sizeof THEMES[0])

static uint16_t th_bg, th_fg = 0xFFFFu, th_quiet;
#undef C_BLACK
#undef C_WHITE
#define C_BLACK th_bg                            /* the background: black in most */
#define C_WHITE th_fg
#define C_QUIET th_quiet
#define C_INK RGB(0, 0, 0)                       /* print on something bright */
static void theme_apply(void)
{
    const theme_t *t = &THEMES[set.theme % NTHEMES];
    C_LINE = t->line, C_DIM = t->dim, C_GRAY = t->gray, C_AMB = t->amb, C_HI = t->hi;
    th_bg = t->bg, th_fg = t->fg, th_quiet = t->quiet;
}
static uint16_t mix(uint16_t a, uint16_t b, int32_t q)       /* from a, q / 32 of the way to b */
{
    const int32_t r = a >> 11, g = a >> 5 & 63, l = a & 31;
    return (uint16_t)((r + ((((b >> 11) - r) * q + 16) >> 5)) << 11 | (g + ((((b >> 5 & 63) - g) * q + 16) >> 5)) << 5 | (l + ((((b & 31) - l) * q + 16) >> 5)));
}
static uint16_t shade(uint16_t c, int32_t q) { return mix(th_bg, c, q * 2); }        /* c at q / 16, over the background */
static uint16_t tint(int32_t q) { return mix(th_bg, th_fg, q); }                     /* a grey of this theme's, q / 32 */

#ifdef PLAT_HOST
#include <math.h>
/* the contrast of two colours as the panel has them, WCAG's, times ten */
static double lum565(uint16_t c)
{
    const double v[3] = {(c >> 11) / 31.0, (c >> 5 & 63) / 63.0, (c & 31) / 31.0}, k[3] = {0.2126, 0.7152, 0.0722};
    double s = 0;
    int i;
    for (i = 0; i < 3; i++) {
        s += k[i] * (v[i] <= 0.03928 ? v[i] / 12.92 : pow((v[i] + 0.055) / 1.055, 2.4));
    }
    return s;
}
static int contrast10(uint16_t a, uint16_t b)
{
    const double x = lum565(a), y = lum565(b);
    return (int)(10.0 * ((x > y ? x : y) + 0.05) / ((x > y ? y : x) + 0.05));
}
static int least(uint16_t c, const theme_t *t)
{
    const int a = contrast10(c, t->bg), b = contrast10(c, t->line);
    return a < b ? a : b;
}
/* main print at 9:1 or more, labels 6.5, everything else that is read 4.5; HIGH CONTRAST: 7, and its labels and values 12 */
static int themes_ok(const uint16_t *hue, uint32_t nhue)
{
    uint32_t i, n;
    int ok = 1;
    for (i = 0; i < NTHEMES; i++) {
        const theme_t *t = &THEMES[i];
        const int high = i == 1u, fg = least(t->fg, t), gray = least(t->gray, t), quiet = least(t->quiet, t), amb = least(t->amb, t), hi = least(t->hi, t);
        int h = 999;
        for (n = 0; n < nhue; n++) {
            const int x = contrast10(hue[n], t->bg), y = contrast10(hue[n], C_INK);
            h = x < h ? x : h;
            h = y < h ? y : h;
        }
        fprintf(stderr, "  %-13s print %d.%d  labels %d.%d  quiet %d.%d  accent %d.%d  values %d.%d  drones %d.%d\n", t->name, fg / 10, fg % 10,
            gray / 10, gray % 10, quiet / 10, quiet % 10, amb / 10, amb % 10, hi / 10, hi % 10, h / 10, h % 10);
        if (fg < (high ? 120 : 90) || gray < (high ? 120 : 65) || quiet < (high ? 70 : 45) || amb < (high ? 70 : 45) || hi < (high ? 120 : 45) || h < 45)
            ok = 0;
    }
    return ok;
}
#endif
