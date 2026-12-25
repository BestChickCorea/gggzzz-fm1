/* SPDX-License-Identifier: MPL-2.0 */
/* The panel: keys, knobs, buttons and their lights. Part of app.c (its order there matters), main loop only. */
/* ---- the panel ---- */

/* OSC ZOOM: every key is a note, for the oscillator SELECT is on: exactly that note, whatever the table adds, and past
 * the two octaves an oscillator reaches, the nearest octave of it. ALL six: the drone's root goes there, its shape kept */
static void zoom_note(uint32_t k)
{
    const int32_t note = drone_snap(&eng, (int32_t)k - 7) * 100;     /* key 0 is F3 */
    cluster_t *c = cl();
    char t[12];
    undo_mark(0);
    if (ui.osc_all)
        c->root_ct = (int16_t)note;
    else {
        const int32_t d = note - c->root_ct - table_ct(c, ui.osc);
        int32_t st = (d + 12050) / 100 - 120;            /* to the nearest semitone, below nought too */
        const int32_t fine = d - st * 100;
        while (st > 24)
            st -= 12;
        while (st < -24)
            st += 12;
        c->osc[ui.osc].offset_st = (int8_t)st;
        c->osc[ui.osc].fine_ct = (int8_t)fine;
    }
    if (!ui.osc_all)
        eng.moves.chords &= (uint8_t)~(1u << ui.cl);     /* (made by hand now) */
    ui.dirty = 1;
    ui.redraw = 1;
    put_name(t, ui.osc_all ? note : osc_ct(c, ui.osc));
    if (ann_on())
        ann_say(t, 0, ANN_NOW);
}

/* CHORD: every key is a note */
static void chord_key(uint32_t k)
{
    const int32_t root = drone_snap(&eng, (int32_t)k - 7);         /* key 0 is F3 */
    char t[24], *p;
    if (one_drone() && then_next() && ui.chord_went)     /* the last key's chord is in; this one's goes to the next drone */
        ui.cl = (uint8_t)((ui.cl + 1u) % DRONE_CLUSTERS);
    ui.chord_went = 1;
    undo_mark(0);
    if (!one_drone())
        ui.chord_note = (int8_t)root;
    chord_play(root, 1);
    p = put_name(t, root * 100);
    *p++ = ' ';
    put(p, drone_chord_name_at(&eng, root, set.chord));
    if (ann_on())
        ann_say(t, 0, ANN_NOW);
}

/* PROG: a key is the step's root, and the next key goes to the next step: play them in. The chord's kind is the one before's */
static void prog_key(uint32_t k)
{
    char t[24], *p;
    undo_mark(0);
    if (ui.prog_went && !ui.pstep_all)
        ui.pstep = (uint8_t)((ui.pstep + 1u) & 7u);
    ui.pstep_all = 0;
    ui.prog_went = 1;
    prog_touch();
    eng.prog.root[ui.pstep] = (int8_t)drone_snap(&eng, (int32_t)k - 7);
    p = put_name(t, eng.prog.root[ui.pstep] * 100);
    *p++ = ' ';
    put(p, drone_chord_name_at(&eng, eng.prog.root[ui.pstep], eng.prog.chord[ui.pstep]));
    if (ann_on())
        ann_say(t, 0, ANN_NOW);
}

static uint32_t solo_here(void)                  /* the solo of the oscillator OSC ZOOM is on; 0 none */
{
    return ui.page == PG_ZOOM && !ui.osc_all ? 1u + ui.cl * DRONE_OSCS + ui.osc : 0u;
}

static void punches_off(void)
{
    uint32_t i;
    for (i = 0; i < DRONE_PUNCHES; i++)
        if (ui.punch_on >> i & 1u && !(ui.keys >> BLACK[i] & 1u))
            eng.punch[i] = 0;
    ui.punch_on = 0;
    ui.redraw = 1;
}

/* SOLO: the keys play one drone, a note at a time, over the others as they are. The last key down has it; let go, the one
 * before it that's still held. Black keys and white: all notes, so what's latched stays and nothing else can be hit */
static void lead_play(void)
{
    uint32_t i, best = NKEYS, f;
    const uint32_t held = ui.keys & ui.pick_keys;
    if (ui.page != PG_SOLO)
        return;
    for (i = 0; i < NKEYS; i++)
        if (held >> i & 1u && (best == NKEYS || (int32_t)(ui.down_at[i] - ui.down_at[best]) >= 0))
            best = i;
    f = plat_lock();
    eng.lead = (uint8_t)(1u + ui.cl);
    if (best < NKEYS) {
        eng.lead_ct = (int16_t)(drone_snap(&eng, (int32_t)best - 7 + set.so_octave * 12) * 100);
        eng.lead_press = (uint8_t)(touch_sensed(best) ? touch_pressure(best) : 0u);
        eng.lead_on = 1;
    } else if (!latching())                      /* (ARP latched: the last note stays) */
        eng.lead_on = 0;
    plat_unlock(f);
}

static void key_change(uint32_t k, int down, uint32_t now)
{
    uint32_t i;
    if (down)
        ui.down_at[k] = now;
    if (!down && (ui.pick_keys >> k & 1u)) {     /* (as it went down, whatever the page is now) */
        ui.pick_keys &= ~(1u << k);
        ui.redraw = 1;
        return;
    }
    if (down && ui.page == PG_PROG && !ui.saving) {
        ui.pick_keys |= 1u << k;
        prog_key(k);
        return;
    }
    if (down && ui.page == PG_CHORD && !ui.saving) {
        ui.pick_keys |= 1u << k;
        chord_key(k);
        if (eng.prog.steps)
            app_say("PROG IS PLAYING", "ITS CHORDS WIN");
        return;
    }
    if (down && scale_page() && !ui.saving) {    /* a note of the scale on or off; what was a named one becomes your own */
        const uint32_t bit = 1u << (k + 5u + 12u - set.key) % 12u;
        const uint32_t m = scale_notes() ^ bit;
        char t[8];
        ui.pick_keys |= 1u << k;
        if (!m) {
            app_say("SCALE", "KEEPS ONE NOTE");
            return;
        }
        set.custom = (uint16_t)m;
        set.scale = (uint8_t)(NSCALES - 1u);
        scale_apply();
        set_touched();
        ui.redraw = 1;
        put_name(t, ((int32_t)k - 7) * 100);
        t[t[1] == '#' ? 2 : 1] = 0;
        if (ann_on())
            ann_say(t, m & bit ? " ON" : " OFF", ANN_NOW);
        return;
    }
    if (down && ui.page == PG_SOLO && !ui.saving) {
        char t[8];
        ui.pick_keys |= 1u << k;
        ui.redraw = 1;
        if (ui.btn >> B_ARP & 1u)
            ui.latch_used = 1;                   /* (held with ARP: the note stays when that's let go, until the next) */
        hit(ui.cl);
        put_name(t, drone_snap(&eng, (int32_t)k - 7 + set.so_octave * 12) * 100);
        if (ann_on())
            ann_say(t, 0, ANN_NOW);
        return;
    }
    if (down && ui.page == PG_ZOOM && !ui.saving) {
        ui.pick_keys |= 1u << k;
        if (ui.btn >> B_ARP & 1u) {              /* with ARP held: alone, or not any more; the note stays */
            ui.solo_lock = (uint8_t)(ui.solo_lock ? 0u : solo_here());
            ui.latch_used = 1;
            ui.pick_solo = 0;
            ui.redraw = 1;
        } else {
            ui.pick_solo = 1;
            zoom_note(k);
        }
        return;
    }
    for (i = 0; i < 8u; i++) {
        if (WHITE[i] == k) {                     /* a touchplate: a tap latches, a hold swells */
            if (down) {
                hit(i);
                if (ui.cl != i) {
                    ui.cl = (uint8_t)i;
                    ui.redraw = 1;
                }
            } else {
                eng.touch[i] = 0;
                if (now - ui.down_at[k] < 260u) {
                    eng.edit[i].on ^= 1u;
                    ui.dirty = 1;
                    if (ann_on())
                        ann_say(eng.edit[i].on ? "DRONE ON" : "DRONE OFF", 0, ANN_NOW);
                }
                ui.redraw = 1;
            }
            return;
        }
        if (WHITE[8u + i] == k) {
            if (down && ui.page == PG_STRIKE && !ui.saving) {
                ui.pick_keys |= 1u << k;
                step_key(i);
            } else if (down)
                scene_key(i);
            else if (ui.save_key == i + 1u) {    /* let go too soon: nothing is written */
                char t[20];
                ui.save_key = 0;
                scene_name(t, i);
                app_say("HOLD IT TO WRITE OVER", t);
            }
            return;
        }
    }
    for (i = 0; i < DRONE_PUNCHES; i++) {
        if (BLACK[i] != k)
            continue;
        if (!down) {
            if (!(ui.punch_on >> i & 1u))
                eng.punch[i] = 0;
        } else if (i < PUNCH_MUTATE && (ui.punch_on >> i & 1u)) {     /* latched: this press lets it go */
            ui.punch_on &= (uint16_t)~(1u << i);
            ui.pick_keys |= 1u << k;             /* (and is nothing more than that) */
            eng.punch[i] = 0;
            ui.redraw = 1;
            return;
        } else if (i < PUNCH_MUTATE && latching()) {
            ui.punch_on |= (uint16_t)(1u << i);
            ui.latch_used = 1;
        } else if (i == PUNCH_MUTATE) {
            undo_mark(0);
            drone_mutate(&eng);
            ui.dirty = 1;
        } else if (i == PUNCH_PANIC) {
            app_panic();
            punches_off();
            eng.punch[i] = 127;
        }
        ui.hot = (uint8_t)(down ? i + 1u : 0u);
        ui.redraw = 1;
        return;
    }
}

static void keys_held(void)                      /* pressure: the touchplates and the punch-ins */
{
    const uint32_t play = ui.keys & ~ui.pick_keys, now = plat_ms();
    uint32_t i, solo = ui.solo_lock;
    if (ui.page == PG_ZOOM && ui.pick_solo && solo_here())      /* a note held past a tap: that oscillator alone. A silent drone: at once */
        for (i = 0; i < NKEYS; i++)
            if ((ui.keys & ui.pick_keys) >> i & 1u && (!cl()->on || now - ui.down_at[i] > 220u))
                solo = solo_here();
    lead_play();
    if (solo != eng.solo) {
        eng.solo = (uint8_t)solo;
        ui.redraw = 1;
    }
    for (i = 0; i < 8u; i++)
        if (play >> WHITE[i] & 1u)
            eng.touch[i] = (uint8_t)(56u + touch_pressure(WHITE[i]) * 71u / 127u);
    for (i = 0; i < PUNCH_MUTATE; i++)
        if (play >> BLACK[i] & 1u) {             /* the top row (C#5 up) has no pressure: all the way */
            uint32_t deep = i == PUNCH_XFM || i == PUNCH_FILTER || i == PUNCH_FREEZE;
            const uint8_t v = deep && touch_sensed(BLACK[i]) ? (uint8_t)(48u + touch_pressure(BLACK[i]) * 79u / 127u) : 127u;
            if (!(ui.punch_on >> i & 1u) || v > eng.punch[i])       /* latched: it stays at the hardest press */
                eng.punch[i] = v;
        }
}

static void octave_step(int32_t n)
{
    char t[8];
    int8_t *o = ui.page == PG_SOLO ? &set.so_octave : &set.octave;     /* (in SOLO: only the one you play) */
    *o = (int8_t)clamp(*o + n, -2, 2);
    set_touched();
    put_sgn(t, *o);
    app_say(ui.page == PG_SOLO ? "SOLO OCTAVE" : "OCTAVE", t);
}

static void chord_where(void)                    /* CHORD has a selection of its own, kept: over all, or into one */
{
    if (ui.page != PG_CHORD)
        return;
    set.chord_how = (uint8_t)((set.chord_how & ~4u) | (ui.all ? 0u : 4u));
    ui.chord_went = 0;
    set_touched();
}

/* where SELECT is: a drone, 0 .. 7, or 8 for ALL. In OSC ZOOM: an oscillator, 0 .. 47, drone after drone; with all six, by drones */
static void select_said(void)
{
    char t[8], *p = put_n(t, ui.cl + 1);
    if (ui.solo_lock)
        ui.solo_lock = (uint8_t)solo_here();     /* (a solo goes along) */
    ui.turned = 1;
    ui.redraw = 1;
    if (!ann_on())
        return;
    if (ui.page != PG_ZOOM)
        ann_say(ui.all ? "ALL DRONES" : "DRONE ", ui.all ? 0 : t, ANN_NOW);
    else {
        *p++ = '.';
        if (ui.osc_all)
            put(p, "ALL");
        else
            put_n(p, ui.osc + 1);
        ann_say("OSC ", t, ANN_NOW);
    }
}

static void select_turn(int32_t n)
{
    int32_t at;
    if (ui.saving)
        return;
    if (ui.page == PG_PROG) {                    /* the chords, and one past the end: a new one */
        char s[4];
        ui.pstep_all = ui.prog_went = 0;
        ui.pstep = (uint8_t)clamp(ui.pstep + n, 0, eng.prog.steps < 8u ? eng.prog.steps : 7);
        if (ui.pstep < eng.prog.steps)
            eng.prog_hold = (uint8_t)(ui.pstep + 1u), ui.prog_ms = plat_ms();     /* (heard as you pass) */
        ui.turned = ui.redraw = 1;
        put_n(s, ui.pstep + 1);
        if (ann_on())
            ann_say("CHORD ", s, ANN_NOW);
        return;
    }
    if (ui.page == PG_RUN) {                     /* the steps */
        char s[4];
        ui.step_all = 0;
        ui.step = (uint8_t)clamp(ui.step + n, 0, (int32_t)DRONE_STEPS_AT(eng.moves.steps) - 1);
        ui.turned = ui.redraw = 1;
        put_n(s, ui.step + 1);
        if (ann_on())
            ann_say("STEP ", s, ANN_NOW);
        return;
    }
    if (ui.page == PG_ZOOM && ui.osc_all)
        ui.cl = (uint8_t)clamp(ui.cl + n, 0, DRONE_CLUSTERS - 1);
    else if (ui.page == PG_ZOOM) {
        at = clamp(ui.cl * (int32_t)DRONE_OSCS + ui.osc + n, 0, DRONE_CLUSTERS * DRONE_OSCS - 1);
        ui.cl = (uint8_t)((uint32_t)at / DRONE_OSCS);
        ui.osc = (uint8_t)((uint32_t)at % DRONE_OSCS);
    } else {
        if (ui.page == PG_SOLO)
            ui.all = 0;                          /* (one plays) */
        at = clamp((ui.all ? (int32_t)DRONE_CLUSTERS : ui.cl) + n, 0, ui.page == PG_SOLO ? DRONE_CLUSTERS - 1 : DRONE_CLUSTERS);
        ui.all = (uint8_t)(at == DRONE_CLUSTERS);
        if (!ui.all)
            ui.cl = (uint8_t)at;
        chord_where();
    }
    select_said();
}

static void select_all(void)                     /* SEL: all of them, or back to the one */
{
    if (ui.saving || ui.page == PG_SOLO || scale_page())
        return;
    if (ui.page == PG_PROG) {
        ui.pstep_all ^= 1u;
        ui.turned = ui.redraw = 1;
        if (ann_on())
            ann_say(ui.pstep_all ? "ALL CHORDS" : "ONE CHORD", 0, ANN_NOW);
        return;
    }
    if (ui.page == PG_RUN) {
        ui.step_all ^= 1u;
        ui.turned = ui.redraw = 1;
        if (ann_on())
            ann_say(ui.step_all ? "ALL STEPS" : "ONE STEP", 0, ANN_NOW);
        return;
    }
    if (ui.page == PG_ZOOM)
        ui.osc_all ^= 1u;
    else {
        ui.all ^= 1u;
        chord_where();
    }
    select_said();
}

/* a page's button: there; there already, its second page and back */
static void page_button(uint32_t p)
{
    if (p == PG_CHORD && !ui.saving && ui.page == PG_CHORD && ui.second)
        page_to(PG_PROG);                        /* (its third) */
    else if (p == PG_PERFORM && !ui.saving && ui.page == PG_PERFORM && !ui.second)
        page_to(PG_SOLO);                        /* (its second, and its third is the knobs' other row) */
    else if (p == PG_PERFORM && !ui.saving && ui.page == PG_SOLO) {
        page_to(PG_PERFORM);
        ui.second = 1;
    } else if (p == PG_FADE && !ui.saving && ui.page == PG_FADE && ui.second)
        page_to(PG_RUN);                         /* (its third) */
    else if (p == PG_FADE && !ui.saving && ui.page == PG_RUN)
        page_to(PG_STRIKE);                      /* (its fourth) */
    else if (p == PG_MOTION && !ui.saving && ui.page == PG_MOTION && ui.second)
        page_to(PG_SWEEP);                       /* (its third) */
    else if (ui.page != p || ui.saving)
        page_to(p);
    else if (two_rows()) {
        ui.second ^= 1u;
        ui.redraw = 1;
        ui.knob_hot = 0;
        if (ann_on())
            ann_say(PAGE[p], ui.second ? " SECOND PAGE" : 0, ANN_NOW);
    }
}

static void button(uint32_t b)
{
    const uint8_t from = ui.page, second = ui.second;
    const uint32_t now = plat_ms();
    switch (b) {
    case B_HOME: page_button(PG_CLUSTER); break;
    case B_EDIT: page_button(PG_ZOOM); break;
    case B_PLAY: page_button(PG_PERFORM); break;
    case B_FX: page_button(PG_FX); break;
    case B_LFO: page_button(PG_MOTION); break;
    case B_SEQ: page_button(PG_CHORD); break;
    case B_ENV: page_button(PG_FADE); break;
    case B_GLO: page_button(PG_SETUP); break;
    case B_REC: undo_go(); return;               /* the last change, there and back */
    case B_SAVE:
        ui.saving ^= 1u;
        ui.redraw = 1;
        if (!ui.saving) {
            app_say("SAVE", "CANCELLED");
            return;
        }
        ui.msg_until = 0;
        eng.solo = ui.solo_lock = 0;
        memcpy(ui.name, scenes[ui.scene].name, sizeof ui.name);
        ui.name_at = 0;
        ui.idea = (uint8_t)now;
        if (ann_on())
            ann_say("SAVE. HOLD A SCENE KEY. SAVE AGAIN CANCELS", 0, ANN_NOW);
        return;
    case B_OCTDN: octave_step(-1); return;
    case B_OCTUP: octave_step(1); return;
    case B_ARP: ui.latch_used = 0; return;       /* (what a tap does is decided when it's let go) */
    case B_SEL: select_all(); return;
    default: return;
    }
    ui.peek_b = (uint8_t)b;                      /* held while a knob is turned, it's only a visit */
    ui.peek_from = from;
    ui.peek_second = second;
    ui.peek_at = now;
    ui.turned = 0;
}

static void button_up(uint32_t b)
{
    if (b == B_ARP && !ui.latch_used) {     /* a tap: every punch-in latches, or none and all let go */
        ui.latch = !(ui.latch || ui.punch_on || ui.solo_lock);     /* (anything latched: a tap always lets go) */
        if (!ui.latch) {
            punches_off();
            ui.solo_lock = 0;
        }
        app_say(ui.latch ? "LATCH ON" : "LATCH OFF", ui.latch ? "EFFECT KEYS STAY" : "ALL EFFECTS LET GO");
    } else if (b == ui.peek_b && ui.peek_at) {
        if (ui.turned) {
            if (ui.page != ui.peek_from)
                page_to(ui.peek_from);
            ui.second = ui.peek_second;
            ui.redraw = 1;
        }
        ui.peek_at = 0;
    }
}

static void input(void)
{
    uint32_t now = plat_ms(), btn = plat_buttons(), keys, ch, k;
    int32_t e;
    touch_poll();
    keys = touch_keys();
    ch = btn ^ ui.btn;
    ui.btn = btn;
    for (k = 0; k < NB; k++)
        if (ch >> k & 1u) {
            if (btn >> k & 1u)
                button(k);
            else
                button_up(k);
        }
    ch = keys ^ ui.keys;
    ui.keys = keys;
    for (k = 0; k < NKEYS; k++)
        if (ch >> k & 1u)
            key_change(k, (int)(keys >> k & 1u), now);
    keys_held();
    if (ui.save_key) {
        if ((int32_t)(now - ui.save_at) >= (int32_t)SAVE_HOLD) {
            k = ui.save_key - 1u;
            ui.save_key = 0;
            scene_save(k);
        } else
            ui.redraw = 1;                       /* (the bar fills) */
    }
    e = plat_enc(EN_SELECT);
    if (e)
        select_turn(e);
    for (k = 0; k < 4u; k++)
        knob_turn(k, plat_enc((int)(EN_K1 + k)));
    knob_turn(4u, plat_enc(EN_PRESET));
    knob_turn(5u, plat_enc(EN_ALGO));
}
void app_input_only(void) { input(); }

static void lights(void)
{
    static const uint8_t PB[NPAGES] = {B_HOME, B_EDIT, B_PLAY, B_FX, B_LFO, B_GLO, B_SEQ, B_ENV, B_LFO, B_PLAY, B_ENV, B_SEQ, B_ENV};
    uint32_t i, k = 0, dk = 0, b = 1u << PB[ui.page];
    const uint32_t blink = plat_ms() >> 8 & 1u, db = 1u << B_HOME | 1u << B_EDIT | 1u << B_PLAY | 1u << B_FX | 1u << B_LFO
                   | 1u << B_GLO | 1u << B_SAVE | 1u << B_SEQ | 1u << B_ARP | 1u << B_SEL
                   | 1u << B_ENV | (was_n ? 1u << B_REC : 0u);
    if (ui.saving && blink)
        b |= 1u << B_SAVE;
    if (ui.page == PG_PROG ? ui.pstep_all : ui.page == PG_RUN ? ui.step_all : ui.page == PG_ZOOM ? ui.osc_all : ui.all)
        b |= 1u << B_SEL;
    if (latching() || ((ui.punch_on || ui.solo_lock) && blink))     /* lit: what you press stays; blinking: something does */
        b |= 1u << B_ARP;
    if ((ui.page == PG_SOLO || scale_page()) && !ui.saving) {     /* a piano. (SEL does nothing here, so it's dark: that's how the emulator knows) */
        for (i = 0; i < NKEYS; i++)
            if (scale_page() || set.scale ? in_key((int32_t)i - 7) : i % 12u == 7u)      /* the scale's notes; without one every C glows */
                dk |= 1u << i;
        k = scale_page() ? dk : ui.keys & ui.pick_keys;
        plat_lights(b & ~(1u << B_SEL), k, db & ~(1u << B_SEL), dk & ~k, 2);
        return;
    }
    if ((ui.page == PG_CHORD || ui.page == PG_PROG) && !ui.saving) {     /* a piano: the chord's notes glow, its root lit */
        const int pr = ui.page == PG_PROG;
        const int32_t root = !pr ? chord_root() : ui.pstep < eng.prog.steps ? drone_snap(&eng, eng.prog.root[ui.pstep]) : -128;
        const uint32_t m = drone_chord_mask_at(&eng, root, pr ? eng.prog.chord[ui.pstep] : set.chord);
        for (i = 0; root != -128 && i < NKEYS; i++) {
            const uint32_t above = (i + 120u - 7u - (uint32_t)root) % 12u;
            if (!above)
                k |= 1u << i;
            else if (m >> above & 1u)
                dk |= 1u << i;
        }
        plat_lights(b, k | (ui.keys & ui.pick_keys), db, dk, 2);
        return;
    }
    if (ui.page == PG_ZOOM && !ui.saving) {      /* a piano: the six notes glow, the selected one lit */
        for (i = 0; i < DRONE_OSCS; i++) {
            const int32_t at = (osc_ct(cl(), i) + 12050) / 100 - 120 + 7;
            if (at >= 0 && at < (int32_t)NKEYS)
                *(ui.osc_all || i == ui.osc ? &k : &dk) |= 1u << at;
        }
        plat_lights(b, k | (ui.keys & ui.pick_keys), db, dk & ~k, 2);
        return;
    }
    for (i = 0; i < 8u; i++) {
        const int on = eng.edit[i].on || eng.touch[i];
        *(on ? &k : &dk) |= 1u << WHITE[i];
        if (ui.page == PG_STRIKE && !ui.saving) {            /* the steps of the drone; the one that plays winks */
            const uint32_t set_ = eng.prog.strike.steps[ui.cl] >> i & 1u, now = i == eng.ctl.hit_at[ui.cl] && eng.ctl.beat < 0.3f;
            *(set_ != now ? &k : &dk) |= 1u << WHITE[8u + i];
        } else
            *(i == ui.scene || i + 1u == ui.blended ? &k : &dk) |= 1u << WHITE[8u + i];
    }
    for (i = 0; i < DRONE_PUNCHES; i++)
        if (eng.punch[i])
            k |= 1u << BLACK[i];
    plat_lights(b, k, db, dk, 1);
}
