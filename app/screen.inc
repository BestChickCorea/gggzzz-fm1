/* SPDX-License-Identifier: MPL-2.0 */
/* The screen: each page's picture. Part of app.c (its order there matters), main loop only. */
/* ---- the screen: a title (0-29), the picture (30-149), the scope (150-181), the knobs (182-239) ---- */
/* Large print (SETUP > PRINT): the small print grows as far as its place lets it, a knob's card gives up its last line
 * for a bigger value, and the control being turned fills the picture (draw_large). M and L have capitals only */
static int capitals(const char *s)
{
    while (*s && (uint8_t)*s < 96u)
        s++;
    return !*s;
}
static const felucca_font_t *face(const char *s, int32_t w, int big)      /* the largest that fits: big, from L down; else from B */
{
    if (big && capitals(s)) {
        if (big > 1 && text_w(&FONT_L, s) <= w)
            return &FONT_L;
        if (text_w(&FONT_M, s) <= w)
            return &FONT_M;
    }
    if (text_w(&FONT_B, s) <= w)
        return &FONT_B;
    return text_w(&FONT_XS, s) <= w ? &FONT_XS : &FONT_T;
}
/* small print, in a place w wide that is centred on y + 6; mid: in the middle of it */
static int32_t small(int32_t x, int32_t y, int32_t w, int mid, const char *s, uint16_t c)
{
    const felucca_font_t *f = set.large ? face(s, w, 0) : &FONT_T;
    return cv_text(mid ? x + (w - text_w(f, s)) / 2 : x, y + 6 - f->h / 2, f, s, c);
}

static const char *const SHORT[DRONE_PUNCHES] = {"XFM", "RING", "SUB1", "SUB2", "SWRM", "FILT", "FRZ", "SPIN", "SAG", "MUT", "STOP"};

/* what is on that you may have forgotten: the latched effects, a solo, an octave. "" when nothing is */
static void status_text(char *p)
{
    uint32_t i, n = 0;
    *p = 0;
    if (eng.prog.steps && ui.page != PG_PROG)
        p = put(p, "PROG ");                     /* (its chords are over the drones' own notes) */
    if (ui.solo_lock)
        p = put(p, "SOLO ");
    for (i = 0; i < DRONE_PUNCHES; i++)
        if (ui.punch_on >> i & 1u && n++ < 3u)
            p = put(put(p, SHORT[i]), " ");
    if (n > 3u)
        p = put_n(put(p, "+"), (int32_t)n - 3);
    if (set.octave)
        put_sgn(put(p, "OCT "), set.octave);
}

static int dev_build(void)                       /* "0.5-dev": the load shows. A release's is only on SETUP */
{
    const char *v = APP_VERSION;
    while (*v && *v != '-')
        v++;
    return *v != 0;
}

static void draw_title(void)
{
    char t[40], *p;
    int32_t left = 0, w;
    const felucca_font_t *f;
    const int marked = !ui.saving && (ui.page == PG_ZOOM || ui.page == PG_CHORD || ui.page == PG_SOLO || ui.page == PG_PROG || scale_page());
    cv_begin(240, 30, C_BLACK);
    if (ui.msg_until || ui.hot) {
        small(6, 1, 150, 0, ui.msg_until ? ui.msg[0] : "EFFECT", C_GRAY);
        left = cv_text(6, set.large ? 15 : 13, &FONT_B, ui.msg_until ? ui.msg[1] : PUNCH[ui.hot - 1u], ui.msg_until ? C_WHITE : C_HI);
    } else {
        p = put(t, ui.saving ? "SAVE AS" : PAGE[ui.page]);
        if (ui.saving) {
        } else if (ui.page == PG_FADE && ui.second) {
            put(t, "GAPS");
        } else if (scale_page()) {
            put(t, "SCALE");
        } else if (ui.page == PG_PROG) {
            if (ui.pstep_all)
                put(p, " ALL");
            else
                put_n(put(p, " "), ui.pstep + 1);
        } else if (ui.page == PG_RUN) {
            put(p, ui.step_all ? " ALL" : "");
            if (!ui.step_all)
                put_n(put(p, " "), ui.step + 1);
        } else if (ui.page == PG_CLUSTER && ui.all) {
            put(t, "ALL DRONES");
        } else if (ui.page == PG_CLUSTER || ui.page == PG_MOTION || ui.page == PG_FADE || ui.page == PG_STRIKE) {
            *p++ = ' ';
            if (ui.all)
                put(p, "ALL");
            else
                put_n(p, ui.cl + 1);
        } else if (ui.page == PG_SOLO) {
            put_n(put(p, " "), ui.cl + 1);
        } else if (ui.page == PG_ZOOM) {
            p = put_n(put(t, "OSC "), ui.cl + 1);
            *p++ = '.';
            if (ui.osc_all)
                put(p, "ALL");
            else
                put_n(p, ui.osc + 1);
        }
        left = cv_text(6, 3, &FONT_M, t, (ui.page == PG_ZOOM || ui.page == PG_SOLO || (ui.page == PG_CLUSTER && !ui.all)) && !ui.saving ? HUE[ui.cl] : C_HI);
        if (!ui.saving && (two_rows() || ui.page == PG_SWEEP || ui.page == PG_SOLO || ui.page == PG_RUN || ui.page == PG_PROG || ui.page == PG_STRIKE)) {      /* dots: which of its pages this is */
            const int32_t dots = ui.page == PG_FADE || ui.page == PG_RUN || ui.page == PG_STRIKE ? 4 : ui.page == PG_MOTION || ui.page == PG_SWEEP || ui.page == PG_PERFORM || ui.page == PG_SOLO || ui.page == PG_CHORD || ui.page == PG_PROG ? 3 : 2;
            const int32_t at = ui.page == PG_STRIKE ? 3 : ui.page == PG_SWEEP || ui.page == PG_RUN || ui.page == PG_PROG || (ui.page == PG_PERFORM && ui.second) ? 2 : ui.page == PG_SOLO ? 1 : ui.second;
            for (w = 0; w < dots; w++)
                cv_rect(left + 5, (dots == 4 ? 1 : dots == 3 ? 3 : 7) + (dots == 4 ? 7 : 8) * w, 5, 5, w == at ? C_WHITE : C_DIM);
            left += 12;
        }
    }
    /* the right side stays: which scene (or, where the keys don't play, what they do), and what is on */
    if (marked)
        put(t, scale_page() ? "KEYS: ON/OFF" : "KEYS: NOTES");
    else {
        p = put(put(put_n(t, ui.scene + 1), " "), scenes[ui.scene].name);
        if (ui.dirty)
            put(p, "*");
    }
    f = set.large ? face(t, 226 - left, 0) : &FONT_T;
    w = text_w(f, t);
    if (234 - w > left + 6) {
        if (marked)
            cv_rect(230 - w, 0, w + 8, f->h + 1, C_HI);
        cv_text(234 - w, marked ? 1 : set.large ? 0 : 3, f, t, marked ? C_INK : C_GRAY);
    }
    status_text(t);
    if (eng.shed)
        put(t, "LIGHT");                         /* the chip is over its limit: oscillators given up */
    if (ui.blended && !t[0])
        put(t, "HALFWAY");
    if (ui.page == PG_SETUP || (!t[0] && dev_build())) {
        p = put(t, two_cores && plat_cpu2_on() ? "2 CORES " : "1 CORE ");
        put(put_n(p, (int32_t)plat_cpu_pct()), eng.shed ? "% LIGHT" : "%");
        w = 1;
    } else
        w = 0;
    f = set.large && f->h < 16u ? face(t, 226 - left, 0) : &FONT_T;     /* (both lines large don't fit) */
    if (234 - text_w(f, t) > left + 6)
        cv_text(234 - text_w(f, t), set.large ? 29 - f->h : 16, f, t, w && !eng.shed ? C_QUIET : C_HI);
    cv_blit(0, 0);
}

/* what oscillator i of drone n sounds, in cents from C0: with OCT, a MIDI note and the SUB keys, without the drift, so
 * a key doesn't flicker. Halfway between two scenes it's wherever it really is */
static int32_t sung_ct(uint32_t n, uint32_t i)
{
    int32_t st;
    if (eng.blend)
        return (int32_t)((eng.ctl.oct[n * DRONE_OSCS + i] + eng.ctl.bend_oct + 14.0f) * 1200.0f + 0.5f) - 12000;
    st = 48 + set.octave * 12 - (eng.punch[PUNCH_SUB2] ? 24 : eng.punch[PUNCH_SUB1] ? 12 : 0);
    if (set.midi_mode != MIDI_POLY_LATCH)
        st += eng.midi_st;
    if (eng.lead == n + 1u)                      /* (SOLO: the key's note) */
        st += (int32_t)(eng.ctl.lead_at * 12.0f + 120.5f) - 120;
    if (eng.lead != n + 1u && eng.moves.lane[LANE_PITCH][eng.ctl.run]) {     /* (the runner's step) */
        const int32_t at = (drone_prog_ct(&eng, n, i, osc_ct(&eng.edit[n], i)) + 12050) / 100 - 120;
        st += drone_walk(&eng, at, eng.moves.lane[LANE_PITCH][eng.ctl.run]) - at;
    }
    return drone_prog_ct(&eng, n, i, osc_ct(&eng.edit[n], i)) + st * 100;
}
/* and its key, 0 = C0. One that's about halfway to the next key belongs to the note it thickens, where the drone has it */
static int32_t sung(uint32_t n, uint32_t i)
{
    const int32_t ct = sung_ct(n, i) + 12050, k = ct / 100 - 120, off = ct % 100 - 50, by = off > 25 ? k + 1 : off < -25 ? k - 1 : k;
    uint32_t j;
    for (j = 0; by != k && j < DRONE_OSCS; j++) {
        const int32_t o = sung_ct(n, j) + 12050, d = o % 100 - 50;
        if (o / 100 - 120 == by && d <= 25 && d >= -25)
            return by;
    }
    return k;
}

/* the keyboard: eight octaves, C0 to B7, the higher four above. A key is filled with the colour of the drone sounding it;
 * shared, it's in bands. The selected drone's keys are bright and whole, the others' darker. Over it, the eight drones
 * (filled as far as they are loud) and the selected one's notes by name */
#define KB_KEYS 96u
static void draw_keyboard(void)
{
    static const uint8_t AT[12] = {0, 0, 1, 1, 2, 3, 3, 4, 4, 5, 5, 6}, UP[12] = {0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0};
    const int solo = ui.page == PG_SOLO, one = solo || (ui.page == PG_CLUSTER && !ui.all);
    uint8_t who[KB_KEYS];                        /* a bit for each drone */
    uint32_t n, i, pass, seen = 0;
    int32_t low = 0, high = 0, x, last = -1;
    char t[8];
    memset(who, 0, sizeof who);
    cv_begin(240, 120, C_BLACK);
    for (n = 0; n < DRONE_CLUSTERS; n++) {
        const int me = solo ? n == ui.cl : ui.page == PG_CLUSTER && (ui.all || n == ui.cl);
        const float amp = drone_level(&eng, n) + eng.ctl.swell[n] * 0.6f;
        const int32_t h = clamp((int32_t)(amp * 13.0f + 0.5f), 0, 13);
        x = 1 + (int32_t)n * 30;
        cv_rect(x, 0, 28, 13, shade(HUE[n], eng.edit[n].on ? 5 : 2));
        cv_rect(x, 13 - h, 28, h, HUE[n]);
        put_n(t, (int32_t)n + 1);
        cv_text(x + 12, 1, &FONT_T, t, h > 8 ? C_INK : eng.edit[n].on ? C_WHITE : C_GRAY);
        if (me)
            cv_rect(x, 14, 28, 2, C_WHITE);
        for (i = 0; i < DRONE_OSCS; i++) {
            const int32_t k = sung(n, i);
            if (!eng.edit[n].osc[i].vol || (amp < 0.02f && !(one && me)))     /* (the selected one's show even while it's silent) */
                continue;
            if (k < 0)
                low = 1;
            else if (k >= (int32_t)KB_KEYS)
                high = 1;
            else
                who[k] |= (uint8_t)(1u << n);
        }
    }
    /* by name, low to high: the selected drone's notes; for all of them, which of the twelve there are */
    for (i = 0, x = 6; i < KB_KEYS; i++) {
        const int32_t silent = one && drone_struck(&eng, ui.cl) + eng.ctl.swell[ui.cl] < 0.02f;
        if (one ? !(who[i] >> ui.cl & 1u) : !who[i] || (seen >> i % 12u & 1u))
            continue;
        seen |= 1u << i % 12u;
        put_name(t, ((int32_t)i - 48) * 100);
        if (!one)
            t[t[1] == '#' ? 2 : 1] = 0;
        if (x + text_w(&FONT_B, t) > 236)
            break;
        x = cv_text(x, 16, &FONT_B, t, silent ? C_QUIET : one ? HUE[ui.cl] : C_WHITE) + 9;
        last = (int32_t)i;
    }
    if (last < 0)
        cv_text(6, 18, &FONT_T, "NO DRONE IS SOUNDING", C_QUIET);
    for (pass = 0; pass < 2u; pass++)            /* the white keys, then the black ones over them */
        for (i = 0; i < KB_KEYS; i++) {
            const uint32_t in = i % 12u, m = who[i], mine = one && (m >> ui.cl & 1u);
            const int32_t y = i < KB_KEYS / 2u ? 79 : 36, h = pass ? 23 : 40, w = pass ? 5 : 7;
            uint32_t many = 0, at = 0;
            if (UP[in] != pass)
                continue;
            x = 8 + (int32_t)((i / 12u % 4u) * 7u + AT[in]) * 8 + (pass ? 5 : 0);
            if (pass)
                cv_rect(x - 1, y, w + 2, h + 1, C_BLACK);
            cv_rect(x, y, w, h, tint(pass ? 3 : 8));
            for (n = 0; n < DRONE_CLUSTERS; n++)
                many += m >> n & 1u;
            if (mine)
                cv_rect(x, y, w, h, drone_struck(&eng, ui.cl) + eng.ctl.swell[ui.cl] < 0.02f ? shade(HUE[ui.cl], 7) : HUE[ui.cl]);
            else
                for (n = 0; n < DRONE_CLUSTERS; n++)
                    if (m >> n & 1u) {           /* (bands: on a white key, below the black ones, where it's whole) */
                        const int32_t from = pass || !at ? (pass ? h * (int32_t)at / (int32_t)many : 0) : h - 17 + 17 * (int32_t)at / (int32_t)many;
                        const int32_t to = at + 1u == many ? h : pass ? h * (int32_t)(at + 1u) / (int32_t)many : h - 17 + 17 * (int32_t)(at + 1u) / (int32_t)many;
                        cv_rect(x, y + from, w, to - from, one ? shade(HUE[n], 7) : HUE[n]);
                        at++;
                    }
            if (!pass && !in) {                  /* each C has its octave's number */
                put_n(t, (int32_t)(i / 12u));
                cv_text(x + 1, y + h - 12, &FONT_T, t, m ? C_INK : C_GRAY);
            }
        }
    if (low)                                     /* off the ends */
        cv_text(1, 92, &FONT_T, "<", C_WHITE);
    if (high)
        cv_text(233, 49, &FONT_T, ">", C_WHITE);
    cv_blit(0, 30);
}

/* EFFECTS: what comes out, low to high: 20 Hz to 20 kHz, 22 pixels an octave, with the filter's curve over it, the notes
 * that sound as ticks under it, and the lowest and highest of them by name */
#define SP_N (DRONE_HEARD / 2u)
#define SP_BARS 74u
static float sp_re[SP_N], sp_im[SP_N], sp_bar[SP_BARS];
static uint32_t sp_top;                          /* the loudest bin: 10.8 Hz each */

static void spectrum(void)                       /* the last 93 ms: 4096 samples as 2048 complex ones */
{
    const uint32_t from = eng.heard_at;
    uint32_t i, j, k, len;
    float best = 0.0f;
    for (i = 0, j = 0; i < SP_N; i++) {          /* windowed, and in bit-reversed order */
        const float a = 0.5f - 0.5f * fm_cosf(2.0f * FM_PI * (float)(2u * i) / (float)DRONE_HEARD);
        const float b = 0.5f - 0.5f * fm_cosf(2.0f * FM_PI * (float)(2u * i + 1u) / (float)DRONE_HEARD);
        sp_re[j] = (float)eng.heard[(from + 2u * i) & (DRONE_HEARD - 1u)] * a;
        sp_im[j] = (float)eng.heard[(from + 2u * i + 1u) & (DRONE_HEARD - 1u)] * b;
        for (k = SP_N >> 1; j & k; k >>= 1)
            j ^= k;
        j |= k;
    }
    for (len = 1; len < SP_N; len <<= 1)
        for (k = 0; k < len; k++) {
            const float wr = fm_cosf(FM_PI * (float)k / (float)len), wi = -fm_sinf(FM_PI * (float)k / (float)len);
            for (i = k; i < SP_N; i += 2u * len) {
                const float r = sp_re[i + len] * wr - sp_im[i + len] * wi, m = sp_re[i + len] * wi + sp_im[i + len] * wr;
                sp_re[i + len] = sp_re[i] - r;
                sp_im[i + len] = sp_im[i] - m;
                sp_re[i] += r;
                sp_im[i] += m;
            }
        }
    for (i = 1; i <= SP_N / 2u; i++) {           /* the two halves apart; each bin's power, 1 = a full sine, in re */
        const uint32_t o = SP_N - i;
        const float er = 0.5f * (sp_re[i] + sp_re[o]), ei = 0.5f * (sp_im[i] - sp_im[o]);
        const float dr = 0.5f * (sp_im[i] + sp_im[o]), di = -0.5f * (sp_re[i] - sp_re[o]);
        const float wr = fm_cosf(FM_PI * (float)i / (float)SP_N), wi = -fm_sinf(FM_PI * (float)i / (float)SP_N);
        const float r = dr * wr - di * wi, m = dr * wi + di * wr;
        const float a = 4.0f / (32768.0f * (float)DRONE_HEARD), s = a * a;
        const float lo = ((er + r) * (er + r) + (ei + m) * (ei + m)) * s, hi = ((er - r) * (er - r) + (ei - m) * (ei - m)) * s;
        sp_re[i] = lo;
        sp_re[o] = hi;
    }
    sp_re[0] = 0.0f;
    for (i = 1; i < SP_N; i++)
        if (sp_re[i] > best) {
            best = sp_re[i];
            sp_top = i;
        }
}

static char *put_hz(char *p, float hz)
{
    const int32_t h = (int32_t)(hz * (hz < 1000.0f ? 1.0f : 0.01f) + 0.5f);
    if (hz < 1000.0f)
        return put(put_n(p, h), " HZ");
    p = put_n(p, h / 10);
    *p++ = '.';
    *p++ = (char)('0' + h % 10);
    return put(p, " KHZ");
}

static void draw_spectrum(void)
{
    static const struct { int16_t x; const char *t; } AXIS[6] = {{23, "30"}, {61, "100"}, {96, "300"}, {135, "1K"}, {170, "3K"}, {207, "10K"}};
    static uint32_t turn;
    const float bin = DRONE_SR / (float)DRONE_HEARD;
    float g = 1.0f, k = 1.0f, lo = 1.0e9f, hi = 0.0f;
    uint32_t i, n, b;
    int32_t x, y, last = 0, lo_ct = 0, hi_ct = 0;
    char t[24], *p;
    eng.listen = 1;
    if (!(turn++ & 1u))
        spectrum();
    cv_begin(240, 120, C_BLACK);
    for (i = 0; i < 6u; i++) {
        cv_rect(AXIS[i].x, 18, 1, 80, C_LINE);
        cv_text(AXIS[i].x - text_w(&FONT_T, AXIS[i].t) / 2, 108, &FONT_T, AXIS[i].t, C_GRAY);
    }
    for (b = 0; b < SP_BARS; b++) {              /* each bar: the loudest bin in it; low down, where bins are wider, between two */
        const float f0 = 20.0f * fm_exp2f((float)b * (3.0f / 22.0f)) / bin, f1 = f0 * 1.0991f;
        const uint32_t i0 = (uint32_t)f0, i1 = (uint32_t)f1;
        float v = 0.0f, db;
        if (i1 == i0)
            v = sp_re[i0] + (sp_re[i0 + 1u] - sp_re[i0]) * (0.5f * (f0 + f1) - (float)i0);
        else
            for (i = i0 + 1u; i <= i1 && i < SP_N; i++)
                v = fm_maxf(v, sp_re[i]);
        db = 3.0103f * fm_log2f(v + 1.0e-12f);
        db = fm_clampf((db + 84.0f) * (80.0f / 72.0f), 0.0f, 80.0f);
        sp_bar[b] = db > sp_bar[b] ? db : fm_maxf(sp_bar[b] - 2.5f, db);     /* up at once, down slowly */
        y = (int32_t)sp_bar[b];
        cv_rect(10 + (int32_t)b * 3, 98 - y, 2, y, C_AMB);
    }
    if (eng.frame) {
        g = eng.frame->master.g;
        k = eng.frame->master.k;
    }
    for (x = 0; x < 222; x += 2) {               /* the filter: level where it lets through, up where it rings, down where it cuts */
        const float w = fm_minf(20.0f * fm_exp2f((float)x * (1.0f / 22.0f)) * (1.0f / DRONE_SR), 0.49f);
        const float r = fm_tanf(FM_PI * w) / g, q = 1.0f - r * r;
        y = 44 + (int32_t)fm_clampf(3.345f * fm_log2f(q * q + k * k * r * r + 1.0e-9f), -26.0f, 53.0f);
        if (x && !(last > 96 && y > 96))
            cv_line(8 + x, last, 10 + x, y, C_WHITE);
        last = y;
    }
    cv_rect(8, 98, 224, 1, C_DIM);
    for (n = 0; n < DRONE_CLUSTERS; n++)         /* the notes under it: where each oscillator's pitch is */
        for (i = 0; i < DRONE_OSCS; i++) {
            const int32_t ct = sung_ct(n, i);
            const float o = (float)(ct - 4800) * (1.0f / 1200.0f), hz = 261.6256f * fm_exp2f(fm_clampf(o, -7.0f, 5.0f));
            if (!eng.edit[n].osc[i].vol || drone_struck(&eng, n) + eng.ctl.swell[n] < 0.02f)
                continue;
            if (hz < lo)
                lo = hz, lo_ct = ct - 4800;
            if (hz > hi)
                hi = hz, hi_ct = ct - 4800;
            x = 10 + (int32_t)(22.0f * fm_log2f(hz * 0.05f));
            cv_rect(clamp(x, 6, 232), 101, 2, 5, HUE[n]);
        }
    if (hi > 0.0f) {
        p = put_name(put(t, "LOW "), lo_ct);
        *p++ = ' ';
        put_hz(p, lo);
        cv_text(6, 1, &FONT_T, t, C_WHITE);
        p = put_name(put(t, "HIGH "), hi_ct);
        *p++ = ' ';
        put_hz(p, hi);
        cv_text(234 - text_w(&FONT_T, t), 1, &FONT_T, t, C_WHITE);
    } else
        cv_text(6, 1, &FONT_T, "NO DRONE IS SOUNDING", C_QUIET);
    cv_blit(0, 30);
}

/* OSC ZOOM: the six side by side. Each: its number, the note it plays, its wave as it is now, its level (the bar) and
 * its place left to right (the tick under it) */
static void draw_zoom(void)
{
    const cluster_t *c = cl();
    uint32_t i;
    int32_t x, j, y, last;
    cv_begin(240, 120, C_BLACK);
    for (i = 0; i < DRONE_OSCS; i++) {
        const osc_param_t *q = &c->osc[i];
        const uint32_t s = ui.cl * DRONE_OSCS + i;
        const int me = ui.osc_all || i == ui.osc, alone = eng.solo == s + 1u, dim = eng.solo && !alone;
        const uint16_t hue = dim ? shade(HUE[ui.cl], 5) : me ? HUE[ui.cl] : shade(HUE[ui.cl], 11);
        const uint32_t wa = q->wave < DRONE_WAVES ? q->wave : c->wave_a, wb = q->wave < DRONE_WAVES ? q->wave : c->wave_b;
        const int16_t *a = drone_tab(&mem, wa, 2), *b = drone_tab(&mem, wb, 2);
        const int32_t ct = osc_ct(c, i);
        char t[16];
        x = 1 + (int32_t)i * 40;
        cv_rect(x, 0, 38, 119, me ? C_LINE : C_BLACK);
        if (me)
            cv_rect(x, 0, 38, 3, HUE[ui.cl]);
        put_n(t, (int32_t)i + 1);
        cv_text(x + 4, 5, &FONT_M, t, me ? C_WHITE : C_QUIET);
        if (alone)
            cv_text(x + 16, 12, &FONT_T, "SOLO", C_WHITE);
        put_name(t, ct);                         /* the nearest note; the cents are on the knobs */
        cv_text(x + 4, 30, &FONT_B, t, dim ? C_QUIET : me ? C_WHITE : C_GRAY);
        for (j = 0, last = 0; j <= 30; j++) {    /* one cycle and a bit */
            const uint32_t at = (uint32_t)j * 21u & 511u;
            y = 59 - (a[at] + (((b[at] - a[at]) * (int32_t)c->morph) >> 7)) / 2700;
            if (j)
                cv_line(x + 3 + j, last, x + 4 + j, y, hue);
            last = y;
        }
        y = q->vol * 30 / 127;
        cv_rect(x + 4, 77, 30, 30, me ? C_BLACK : C_LINE);
        cv_rect(x + 4, 107 - y, 30, y, hue);
        cv_rect(x + 4, 113, 30, 1, C_DIM);
        cv_rect(x + 4 + (q->pan + 64) * 27 / 127, 111, 3, 5, me ? C_WHITE : C_GRAY);
    }
    cv_blit(0, 30);
}

/* MOTION: the eight side by side. Each: its number, its shape with a dot where it is now, its rate, its four depths */
static void draw_motion(void)
{
    uint32_t i, j;
    cv_begin(240, 120, C_BLACK);
    for (i = 0; i < DRONE_CLUSTERS; i++) {
        const motion_t *m = &eng.motion[i];
        const int me = ui.all || i == ui.cl;
        const uint16_t hue = me ? HUE[i] : shade(HUE[i], 11);
        const int32_t x = 1 + (int32_t)i * 30, h = (int32_t)(drone_rate_hz(m->rate) * 100.0f + 0.5f);
        const uint8_t *d = &m->morph;
        int32_t y, last = 0, q;
        char t[12], *p;
        cv_rect(x, 0, 28, 119, me ? C_LINE : C_BLACK);
        if (me)
            cv_rect(x, 0, 28, 3, HUE[i]);
        put_n(t, (int32_t)i + 1);
        cv_text(x + 3, 5, &FONT_B, t, me ? C_WHITE : eng.edit[i].on ? hue : C_QUIET);
        for (q = 0; q <= 22; q++) {              /* one turn */
            y = m->shape == SHAPE_TRI ? (q < 6 ? q * 2 : q < 17 ? 22 - q * 2 : q * 2 - 44)
              : m->shape == SHAPE_RAMP ? q - 11 : m->shape == SHAPE_SQUARE ? (q < 11 ? 10 : -10)
              : m->shape == SHAPE_RANDOM ? (q < 6 ? 4 : q < 12 ? -8 : q < 17 ? 9 : -3)
              : (int32_t)(fm_sin_turns((float)q * (1.0f / 22.0f)) * 10.5f);
            y = 37 - y;
            if (q)
                cv_line(x + 2 + q, last, x + 3 + q, y, shade(hue, 9));
            last = y;
        }
        q = x + 2 + (int32_t)(eng.ctl.lfo[i] >> 16) * 21 / 65536;
        cv_rect(q, 35 - (int32_t)(eng.ctl.lfo_v[i] * 10.5f), 4, 4, C_WHITE);
        p = put_n(t, h / 100);
        *p++ = '.';
        *p++ = (char)('0' + h / 10 % 10);
        *p++ = (char)('0' + h % 10);
        *p = 0;
        cv_text(x + 3, 52, &FONT_T, t, me ? C_WHITE : C_GRAY);
        for (j = 0; j < 4u; j++) {               /* morph, pan, level, pitch */
            y = d[j] * 46 / 127;
            cv_rect(x + 2 + (int32_t)j * 6, 68, 5, 47, me ? C_BLACK : C_LINE);
            cv_rect(x + 2 + (int32_t)j * 6, 115 - y, 5, y, hue);
        }
    }
    cv_blit(0, 30);
}

/* CHORD: its name, the note each drone (or each of the six inside one) has, and the keys it falls on */
static void draw_chord(void)
{
    static const uint8_t UP[12] = {0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0};
    const int32_t root = chord_root();
    const uint32_t m = drone_chord_mask_at(&eng, root, set.chord), n = one_drone() ? DRONE_OSCS : DRONE_CLUSTERS;
    const int32_t w = 240 / (int32_t)n;
    uint32_t i;
    int32_t x;
    char t[28], *p = t;
    cv_begin(240, 120, C_BLACK);
    if (root != -128 && !one_drone()) {
        p = put_name(t, root * 100);
        *p++ = ' ';
        put(p, drone_chord_name_at(&eng, root, set.chord));
        cv_text(6, 4, &FONT_L, t, C_HI);
    } else if (!one_drone())
        cv_text(6, 8, &FONT_M, "PRESS A KEY: ALL 8", C_HI);
    else {                                       /* into one: which, and its root with the chord a knob or a key puts there */
        put_n(put(t, "DRONE "), ui.cl + 1);
        x = cv_text(6, 8, &FONT_M, t, HUE[ui.cl]);
        p = put_name(t, root * 100);
        *p++ = ' ';
        put(p, drone_chord_name_at(&eng, root, set.chord));
        cv_text(x + 10, 8, &FONT_M, t, C_HI);
    }
    for (i = 0; i < n; i++) {                    /* what's there now, wherever it came from */
        const cluster_t *c = one_drone() ? cl() : &eng.edit[i];
        const int32_t ct = one_drone() ? c->root_ct + c->osc[i].offset_st * 100 + c->osc[i].fine_ct
                         + (int32_t)(kSpreadTables[c->table][i] * (float)c->spread * (float)eng.master.tension * (1200.0f / (127.0f * 64.0f))) : c->root_ct;
        const uint16_t hue = HUE[one_drone() ? ui.cl : i];
        x = (int32_t)i * w;
        cv_rect(x + 1, 42, w - 2, 34, C_LINE);
        cv_rect(x + 1, 42, w - 2, 2, c->on ? hue : C_DIM);
        put_n(t, (int32_t)i + 1);
        cv_text(x + 4, 46, &FONT_T, t, C_GRAY);
        put_name(t, ct);
        cv_text(x + 4, 58, text_w(&FONT_B, t) > w - 6 ? &FONT_T : &FONT_B, t, c->on ? C_WHITE : C_GRAY);
    }
    for (i = 0, x = 3; i < NKEYS; i++) {         /* the FM-1's own keys, F3 .. G5 */
        const uint32_t note = (i + 5u) % 12u, above = (i + 120u - 7u - (uint32_t)root) % 12u;
        const uint16_t col = root == -128 ? C_DIM : !above ? C_WHITE : m >> above & 1u ? C_AMB : C_DIM;
        if (UP[note])
            cv_rect(x - 6, 82, 11, 15, col);
        else {
            cv_rect(x, 99, 13, 18, col);
            x += 15;
        }
    }
    cv_blit(0, 30);
}

/* FADES: how each drone comes and goes, drawn to a scale of steps, not seconds; and how loud it is now */
static void draw_fades(void)
{
    uint32_t i;
    cv_begin(240, 120, C_BLACK);
    for (i = 0; i < DRONE_CLUSTERS; i++) {
        const int me = ui.all || i == ui.cl;
        const int32_t x = 1 + (int32_t)i * 30, in = (int32_t)drone_fade_at(eng.motion[i].fade_in, 0), out = (int32_t)drone_fade_at(eng.motion[i].fade_out, 1);
        const int32_t h = (int32_t)(eng.ctl.gate[i] * 40.0f + 0.5f), top = x + 2 + in;
        const uint16_t hue = me ? HUE[i] : shade(HUE[i], 11);
        char t[12], *p;
        cv_rect(x, 0, 28, 119, me ? C_LINE : C_BLACK);
        if (me)
            cv_rect(x, 0, 28, 3, HUE[i]);
        put_n(t, (int32_t)i + 1);
        cv_text(x + 3, 5, &FONT_B, t, me ? C_WHITE : eng.edit[i].on ? hue : C_QUIET);
        cv_line(x + 2, 44, top, 26, hue);
        cv_line(top, 26, top + 2, 26, hue);
        cv_line(top + 2, 26, top + 3 + out, 44, hue);
        p = put_fade(t, (uint32_t)in, 0);
        p[-2] = 0;                               /* (no " S") */
        cv_text(x + 3, 48, &FONT_T, t, me ? C_WHITE : C_GRAY);
        p = put_fade(t, (uint32_t)out, 1);
        p[-2] = 0;
        cv_text(x + 3, 61, &FONT_T, t, me ? C_WHITE : C_GRAY);
        cv_rect(x + 3, 76, 22, 40, me ? C_BLACK : C_LINE);
        cv_rect(x + 3, 116 - h, 22, h, hue);
    }
    cv_blit(0, 30);
}

/* FADES' second page: the gaps. A row for each drone that's on, eight steps across: filled where it sounds, dark where it
 * drops out, for as much of the step as LENGTH says; how dark is GAPS. The line is where it is now */
static void draw_gaps(void)
{
    uint32_t i, s, k = 0, n = 0;
    const uint32_t first = eng.ctl.step & ~7u;
    const int32_t cut = (int32_t)(DRONE_LEN_AT(eng.moves.len) * 25u / 128u) + 1;
    const uint32_t dark = 14u - eng.moves.gap * 13u / 127u;
    for (i = 0; i < DRONE_CLUSTERS; i++)
        n += eng.edit[i].on;
    cv_begin(240, 120, C_BLACK);
    for (i = 0; i < DRONE_CLUSTERS; i++) {
        const int32_t y = 1 + (int32_t)i * 15;
        char t[4];
        put_n(t, (int32_t)i + 1);
        cv_text(3, y, &FONT_T, t, eng.edit[i].on ? HUE[i] : C_QUIET);
        for (s = 0; s < 8u; s++) {
            const int32_t x = 16 + (int32_t)s * 28;
            const int here = first + s == eng.ctl.step;
            if (!eng.edit[i].on) {
                cv_rect(x, y + 6, 26, 1, C_LINE);
                continue;
            }
            cv_rect(x, y, 26, 13, here ? HUE[i] : shade(HUE[i], 11));
            if (eng.moves.gap && drone_gap_down(eng.moves.kind, first + s, n) >> k & 1u)
                cv_rect(x, y, cut, 13, shade(HUE[i], dark));
        }
        k += eng.edit[i].on;
    }
    cv_rect(16 + (int32_t)(((float)(eng.ctl.step & 7u) + eng.ctl.beat) * 28.0f), 0, 2, 120, C_WHITE);
    if (!n)
        cv_text(40, 50, &FONT_T, "TURN ON SOME DRONES", C_WHITE);
    else if (!eng.moves.gap) {
        cv_rect(36, 48, 168, 18, C_BLACK);
        cv_text(42, 51, &FONT_T, "KNOB 1 OPENS THE GAPS", C_WHITE);
    }
    cv_blit(0, 30);
}

/* RUNNER: a lane's eight steps, up or down from where the knob is set; the one playing is bright. Under them, the other lanes, small */
static void draw_run(void)
{
    static const uint16_t LH[DRONE_LANES] = {RGB(255, 170, 40), RGB(90, 200, 255), RGB(255, 120, 100), RGB(150, 230, 90)};
    uint32_t i, k;
    const uint32_t steps = DRONE_STEPS_AT(eng.moves.steps);
    char t[8];
    cv_begin(240, 120, C_BLACK);
    for (i = 0; i < 8u; i++) {
        const int32_t x = 2 + (int32_t)i * 30, v = eng.moves.lane[ui.lane][i], h = v * 38 / (ui.lane == LANE_PITCH ? DRONE_LANE_NOTES : 64);
        const int in = i < steps, me = in && (ui.step_all || i == ui.step), now = i == eng.ctl.run;
        cv_rect(x, 0, 26, 82, me ? tint(8) : in ? C_LINE : C_BLACK);
        if (in)
            cv_rect(x, h < 0 ? 41 : 41 - h, 26, h < 0 ? -h : h ? h : 1, now ? C_WHITE : LH[ui.lane]);
        cv_rect(x, 41, 26, 1, in ? C_GRAY : C_LINE);
        if (me)
            cv_rect(x, 83, 26, 2, C_WHITE);
        if (in && ui.lane == LANE_PITCH && v) {
            put_sgn(t, v);
            cv_text(x + 3, v > 0 ? 66 : 3, &FONT_T, t, C_WHITE);
        }
        for (k = 0; k < DRONE_LANES; k++) {      /* all four, so you see what else runs */
            const int32_t s = eng.moves.lane[k][i] * 3 / (k == LANE_PITCH ? DRONE_LANE_NOTES : 64), y = 91 + (int32_t)k * 8;
            cv_rect(x, y, 26, 1, in ? k == ui.lane ? C_GRAY : C_LINE : C_BLACK);
            if (in && eng.moves.lane[k][i])
                cv_rect(x, s < 0 ? y : y - s, 26, (s < 0 ? -s : s) + 1, now ? C_WHITE : LH[k]);
        }
    }
    cv_blit(0, 30);
}

/* STRIKE: a row a drone, a box a step; its bar is what still rings. The step each is on is lit, each by its own loop */
static void draw_strike(void)
{
    const strikes_t *s = &eng.prog.strike;
    uint32_t n, i;
    char t[4];
    cv_begin(240, 120, C_BLACK);
    for (n = 0; n < DRONE_CLUSTERS; n++) {
        const int32_t y = (int32_t)n * 15, me = ui.all || n == ui.cl;
        const uint32_t loop = DRONE_LOOP_AT(s->loop[n]);
        const int live = eng.edit[n].on && s->depth[n];
        if (me)
            cv_rect(0, y, 240, 14, tint(5));
        put_n(t, (int32_t)n + 1);
        cv_text(3, y + 1, &FONT_T, t, me ? C_WHITE : live ? C_GRAY : C_QUIET);
        cv_rect(16, y + 5, 26, 4, C_LINE);
        cv_rect(16, y + 5, (int32_t)(eng.ctl.env[n] * eng.ctl.dep[n] * 26.0f + 0.5f), 4, HUE[n]);
        for (i = 0; i < 8u; i++) {
            const int32_t x = 48 + (int32_t)i * 24;
            const int in = i < loop, now = in && live && i == eng.ctl.hit_at[n];
            if (s->steps[n] >> i & 1u)
                cv_rect(x, y + 2, 21, 10, !in ? C_LINE : now ? C_WHITE : shade(HUE[n], live ? 16u : 7u));
            else if (in)
                cv_rect(x, y + (now ? 5 : 6), 21, now ? 4 : 2, now ? C_GRAY : C_DIM);
        }
    }
    cv_blit(0, 30);
}

/* PROG: the chords, four over four, by what the scale makes of them. The one playing is lit, with how far it has got under it */
static void draw_prog(void)
{
    uint32_t i;
    const prog_t *p = &eng.prog;
    const uint32_t e = DRONE_PROG_AT(p->every);
    char t[8];
    cv_begin(240, 120, C_BLACK);
    for (i = 0; i < 8u; i++) {
        const int32_t x = 1 + (int32_t)(i & 3u) * 60, y = i > 3u ? 61 : 0;
        const int in = i < p->steps, now = in && i == eng.ctl.prog_at, me = i == ui.pstep || (ui.pstep_all && in);
        const int32_t root = drone_snap(&eng, p->root[i]);
        cv_rect(x, y, 57, 57, now ? C_AMB : in ? C_LINE : tint(2));
        put_n(t, (int32_t)i + 1);
        cv_text(x + 4, y + 2, &FONT_T, t, now ? C_INK : in ? C_GRAY : C_QUIET);
        if (in) {
            const char *name = drone_chord_name_at(&eng, root, p->chord[i]);
            put_name(t, root * 100);
            t[t[1] == '#' ? 2 : 1] = 0;
            cv_text(x + 16, y + 10, &FONT_M, t, now ? C_INK : C_WHITE);
            cv_text(x + 4, y + 38, &FONT_T, name, now ? C_INK : C_HI);
            if (now && !eng.prog_hold)
                cv_rect(x, y + 52, 1 + (int32_t)(((float)(eng.ctl.step & ((1u << e) - 1u)) + eng.ctl.beat) * 56.0f / (float)(1u << e)), 3, C_BLACK);
        } else if (i == p->steps)
            cv_text(x + 16, y + 21, &FONT_T, i ? "+ KEY" : "PLAY", me ? C_WHITE : C_GRAY);
        if (me)
            cv_rect(x, y + 55, 57, 2, C_WHITE);
    }
    if (!p->steps)
        cv_text(66, 21, &FONT_T, "KEYS: EACH ONE IS A CHORD", C_WHITE);
    cv_blit(0, 30);
}

/* SCALE: an octave of keys, filled where the note is in; the key note is white. The FM-1's own keys turn them on and off */
static void draw_scale(void)
{
    static const uint8_t AT[12] = {0, 0, 1, 1, 2, 3, 3, 4, 4, 5, 5, 6}, UP[12] = {0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0};
    uint32_t pass, i;
    char t[8];
    cv_begin(240, 120, C_BLACK);
    for (pass = 0; pass < 2u; pass++)
        for (i = 0; i < 12u; i++) {
            const int in = in_key((int32_t)i), home = set.scale && i == set.key;
            const int32_t x = 2 + AT[i] * 34 + (pass ? 23 : 0), w = pass ? 22 : 32, h = pass ? 70 : 118;
            if (UP[i] != pass)
                continue;
            if (pass)
                cv_rect(x - 2, 0, w + 4, h + 2, C_BLACK);
            cv_rect(x, 0, w, h, in ? home ? C_WHITE : set.scale ? C_AMB : shade(C_AMB, 9) : tint(pass ? 3 : 7));
            put_name(t, (int32_t)i * 100);
            t[t[1] == '#' ? 2 : 1] = 0;
            cv_text(x + (w - text_w(&FONT_B, t)) / 2, h - 20, &FONT_B, t, in ? C_INK : C_GRAY);
        }
    cv_blit(0, 30);
}

/* SAVE: the name to be, a letter at a time, over the eight places it can go */
static void draw_save(void)
{
    uint32_t i;
    int32_t x = 6;
    char t[20];
    cv_begin(240, 120, C_BLACK);
    for (i = 0; i < 11u; i++) {
        const int here = i == ui.name_at;
        t[0] = ui.name[i] ? ui.name[i] : ' ';
        t[1] = 0;
        cv_rect(x, 2, 19, 28, here ? C_HI : C_LINE);
        cv_text(x + (19 - text_w(&FONT_M, t)) / 2, 4, &FONT_M, t, here ? C_INK : C_WHITE);
        x += 21;
    }
    for (i = 0; i < DRONE_SCENES; i++) {
        const int32_t y = 38 + (int32_t)(i % 4u) * 20;
        x = 4 + (int32_t)(i / 4u) * 118;
        cv_rect(x, y, 115, 18, i == ui.scene ? shade(C_AMB, 5) : C_LINE);
        if (ui.save_key == i + 1u)
            cv_rect(x, y, clamp((int32_t)(plat_ms() - ui.save_at) * 115 / (int32_t)SAVE_HOLD, 0, 115), 18, shade(C_AMB, 8));
        scene_name(t, i);
        small(x + 5, y + 3, 107, 0, t, ui.save_key == i + 1u || i == ui.scene ? C_WHITE : C_GRAY);
    }
    cv_blit(0, 30);
}

static void draw_perform(uint32_t half)          /* the key map: what each key does */
{
    uint32_t i;
    char t[24];
    cv_begin(240, 60, C_BLACK);
    if (!half) {                                 /* the punch-ins, over the plates they sit between */
        for (i = 0; i < DRONE_PUNCHES; i++) {
            const int32_t x = 3 + (int32_t)(i % 6u) * 39 + (i >= 6u ? 20 : 0), y = i < 6u ? 2 : 31, on = eng.punch[i] != 0;
            const int stays = ui.punch_on >> i & 1;
            cv_rect(x, y, 37, 26, on ? C_HI : C_LINE);
            small(x + 1, y + 7, 35, 1, SHORT[i], on ? C_INK : C_GRAY);
            if (stays)
                cv_rect(x + 3, y + 21, 31, 3, C_BLACK);     /* latched: underlined */
        }
        cv_blit(0, 30);
        return;
    }
    for (i = 0; i < 8u; i++) {                   /* the touchplates, filled as far as they are pressed */
        const int32_t x = 3 + (int32_t)i * 29, h = (int32_t)(eng.ctl.swell[i] * 26.0f);
        cv_rect(x, 2, 27, 28, eng.edit[i].on ? shade(HUE[i], 8) : C_LINE);
        cv_rect(x, 30 - h, 27, h, HUE[i]);
        put_n(t, (int32_t)i + 1);
        small(x, 10, 27, 1, t, C_WHITE);
        cv_rect(x, 33, 27, 24, i == ui.scene || i + 1u == ui.blended ? C_HI : C_LINE);
        put(t, "S");
        put_n(t + 1, (int32_t)i + 1);
        small(x, 39, 27, 1, t, i == ui.scene || i + 1u == ui.blended ? C_INK : C_GRAY);
    }
    cv_blit(0, 90);
}

static void draw_scope(void)
{
    int32_t i, at = 0, y, last;
    cv_begin(240, 32, C_BLACK);
    if (set.large) {                             /* no scope: its place goes to the print */
        for (i = 0; i < 2; i++) {
            const uint32_t id = param_at(4u + (uint32_t)i, ui.second);
            const int32_t x = 3 + i * 119;
            knob_t kn;
            if (ui.saving) {
                cv_text(6, i * 16, &FONT_B, i ? "SAVE BUTTON: CANCEL" : "HOLD A KEY TO SAVE THERE", C_GRAY);
                continue;
            }
            if (id == P_NONE)
                continue;
            param_show(id, &kn);
            cv_text(x, 0, face(kn.name, 114, 0), kn.name, C_GRAY);
            cv_text(x, 16, face(kn.val, 114, 0), kn.val, ui.knob_hot == 5 + i ? C_WHITE : C_HI);
        }
        cv_blit(0, 150);
        return;
    }
    if (ui.saving)
        cv_text(6, 1, &FONT_T, "HOLD A SCENE KEY TO WRITE OVER IT   SAVE: CANCEL", C_GRAY);
    else
        for (i = 0; i < 2; i++) {                /* left PRESETS, right ALGORITHM, as on the panel */
            const uint32_t id = param_at(4u + (uint32_t)i, ui.second);
            const int hot = ui.knob_hot == 5 + i;
            knob_t kn;
            int32_t x = 6 + i * 122;
            if (id == P_NONE)
                continue;
            param_show(id, &kn);
            if (text_w(&FONT_T, kn.name) + text_w(&FONT_T, kn.val) + 6 < 114)
                x = cv_text(x, 1, &FONT_T, kn.name, hot ? C_WHITE : C_GRAY) + 5;
            cv_text(x, 1, &FONT_T, kn.val, hot ? C_WHITE : C_AMB);
        }
    {   /* from a rise through zero, so it stands still; as tall as it can be, up to eight times */
        int8_t w[DRONE_SCOPE];
        const uint32_t from = eng.scope_at;
        int32_t top = 16;
        for (i = 0; i < (int32_t)DRONE_SCOPE; i++) {
            w[i] = eng.scope[(from + (uint32_t)i) & (DRONE_SCOPE - 1u)];
            if (w[i] > top || -w[i] > top)
                top = w[i] < 0 ? -w[i] : w[i];
        }
        for (i = 1; i < 134; i++)
            if (w[i - 1] < 0 && w[i] >= 0) {
                at = i;
                break;
            }
        last = 22 - w[at] * 9 / top;
        for (i = 1; i <= 120; i++) {
            y = 22 - w[at + i] * 9 / top;
            cv_line((i - 1) * 2, last, i * 2, y, C_AMB);
            last = y;
        }
    }
    cv_blit(0, 150);
}

static void draw_knobs(void)
{
    static const char *const NAME[4] = {"PLACE", "LETTER", "IDEAS", "CLEAR"};
    uint32_t k;
    cv_begin(240, 58, C_BLACK);
    for (k = 0; k < 4u; k++) {
        const int32_t x = 2 + (int32_t)k * 60;
        const int hot = ui.knob_hot == k + 1u, second = ui.second;
        const uint32_t id = param_at(k, second), other = param_next(k);
        const felucca_font_t *f = &FONT_B;
        knob_t kn;
        if (ui.saving) {
            kn.name = NAME[k];
            kn.mixed = 0;
            kn.frac = 255;
            put(kn.val, k == 2u ? "TURN" : "TURN >");
            if (k == 0u)
                put_n(kn.val, ui.name_at + 1);
            else if (k == 1u) {
                kn.val[0] = ui.name[ui.name_at];
                kn.val[1] = 0;
                if (!kn.val[0] || kn.val[0] == ' ')
                    put(kn.val, "SPACE");
            }
        } else
            param_show(id, &kn);
        cv_rect(x, 0, 57, 57, C_LINE);
        if (second)
            cv_rect(x, 0, 57, 2, C_AMB);
        if (set.large) {
            const int about = kn.mixed && PARAM[id].reads < R_LIST;
            cv_text(x + 3, 3, text_w(&FONT_XS, kn.name) <= 53 ? &FONT_XS : &FONT_T, kn.name, C_GRAY);
            f = face(kn.val, about ? 43 : 53, 1);
            if (about)
                cv_text(x + 2, 22, &FONT_B, "~", C_GRAY);
            cv_text(x + 3 + (about ? 9 : 0), 32 - f->h / 2, f, kn.val, hot ? C_WHITE : C_HI);
            if (kn.frac != 255u) {
                cv_rect(x + 4, 48, 49, 5, C_DIM);
                cv_rect(x + 4, 48, (int32_t)kn.frac * 49 / 127, 5, hot ? C_WHITE : C_AMB);
            }
            continue;
        }
        cv_text(x + 4, 3, &FONT_T, kn.name, C_GRAY);
        {
            const int about = kn.mixed && PARAM[id].reads < R_LIST;
            const int32_t in = x + 4 + (about ? 9 : 0);
            if (text_w(f, kn.val) > x + 55 - in)
                f = &FONT_T;
            if (about)                           /* (the small face has no ~) */
                cv_text(x + 3, 17, &FONT_B, "~", C_GRAY);
            cv_text(in, f == &FONT_T ? 20 : 17, f, kn.val, hot ? C_WHITE : C_HI);
        }
        if (kn.frac != 255u) {
            cv_rect(x + 4, 38, 49, 3, C_DIM);
            cv_rect(x + 4, 38, (int32_t)kn.frac * 49 / 127, 3, hot ? C_WHITE : C_AMB);
        }
        if (!ui.saving && other != P_NONE && other != id)     /* what the page's button would bring */
            cv_text(x + 4, 44, &FONT_T, PARAM[other].name, C_QUIET);
    }
    cv_blit(0, 182);
}

/* the control being turned, over the picture: its value at twice the largest face where that fits */
static void draw_large(void)
{
    const uint32_t id = param_at(ui.knob_hot - 1u, ui.second);
    const int32_t top = 32;
    const felucca_font_t *f;
    knob_t kn;
    int32_t w, x, y;
    param_show(id, &kn);
    cv_begin(240, 120, C_BLACK);
    f = face(kn.val, 228, 2);
    w = text_w(f, kn.val);
    if (w <= 114) {                              /* drawn at the top, then doubled into its place, the last pixel first */
        cv_text(0, 0, f, kn.val, C_WHITE);
        for (y = f->h - 1; y >= 0; y--)
            for (x = w - 1; x >= 0; x--) {
                const uint16_t c = cv_px[y * 240 + x];
                uint16_t *to = &cv_px[(top + y * 2) * 240 + 6 + x * 2];
                to[0] = to[1] = to[240] = to[241] = c;
            }
        cv_rect(0, 0, 240, top, C_BLACK);
    } else
        cv_text(6, top + 32 - f->h / 2, f, kn.val, C_WHITE);
    x = cv_text(6, 3, face(kn.name, 150, 1), kn.name, C_HI);
    if (kn.mixed && PARAM[id].reads < R_LIST)
        cv_text(x + 8, 8, &FONT_B, "ABOUT", C_GRAY);
    if (kn.frac != 255u) {
        cv_rect(6, 104, 228, 12, C_DIM);
        cv_rect(6, 104, (int32_t)kn.frac * 228 / 127, 12, C_AMB);
    }
    cv_blit(0, 30);
}
