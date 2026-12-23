/* SPDX-License-Identifier: MPL-2.0 */
/* Scenes: going to one, saving, and what the keys do on the pages where they aren't drones. Part of app.c (its order there matters), main loop only. */
/* ---- scenes ---- */
static void scene_name(char *p, uint32_t i) { put(put(put_n(p, (int32_t)i + 1), " "), scenes[i].name); }

/* SAVE, with drones sounding: the sound ducks first (it glides, 6 ms), the pause comes in the silence, and it's back */
static void scenes_write(void)
{
    char t[20];
    int rc = backup_held ? -1 : plat_store_save(OBJ_SCENES, scenes, sizeof scenes);
    if (!rc && ui.progs_new) {
        rc = plat_store_save(OBJ_PROGS, progs, sizeof progs);
        ui.progs_new = (uint8_t)(rc != 0);
    }
    ui.write_at = 0;
    if (!backup_held)
        settings_save();                         /* (the one pause does for both) */
    hush = 0;
    scene_name(t, set.scene);
    app_say(rc ? "NOT SAVED" : "SAVED", t);
}

static void scene_save(uint32_t i)
{
    uint32_t n = sizeof ui.name;
    while (n && (!ui.name[n - 1u] || ui.name[n - 1u] == ' '))
        ui.name[--n] = 0;                        /* no spaces after it */
    if (!ui.name[0])
        put_n(put(ui.name, "SCENE "), (int32_t)i + 1);
    memcpy(scenes[i].name, ui.name, sizeof ui.name);
    drone_scene_capture(&eng, &scenes[i]);
    if (memcmp(&progs[i], &eng.prog, sizeof progs[i])) {
        progs[i] = eng.prog;
        ui.progs_new = 1;                        /* (written only when there's a new one: the pause is shorter) */
    }
    ui.saving = ui.dirty = 0;
    was[0].dirty = was[1].dirty = 1;             /* (what was isn't what's saved any more) */
    set.scene = ui.scene = (uint8_t)i;
    hush = 1;
    ui.write_at = plat_ms() | 1u;
}

#define SAVE_HOLD 700u                           /* ms: a scene's key held this long writes over it */
static void scene_go(uint32_t i, int half)       /* glide to it, or halfway from here */
{
    char t[20];
    uint32_t f;
    undo_mark(1);
    f = plat_lock();
    if (half) {
        drone_scene_blend(&eng, &scenes[i]);
        ui.blended = (uint8_t)(i + 1u);
    } else {
        drone_scene_recall(&eng, &scenes[i], secs(set.morph_i));
        eng.prog = progs[i];
        ui.scene = (uint8_t)i;
        ui.blended = 0;
    }
    plat_unlock(f);
    ui.chord_note = -128;                        /* (other roots now) */
    ui.dirty = 0;
    if (!ui.blended) {
        set.scene = (uint8_t)i;
        set_touched();
    }
    scene_name(t, i);
    app_say(ui.blended ? "HALFWAY TO" : "MORPHING TO", t);
}

/* STRIKE: an upper white key is a step of the selected drone, or of all. The first one makes a drone a struck one */
static void step_key(uint32_t i)
{
    strikes_t *const s = &eng.prog.strike;
    const int on = !(s->steps[ui.cl] >> i & 1u);
    char t[8];
    uint32_t n;
    undo_mark(0);
    for (n = 0; n < DRONE_CLUSTERS; n++) {
        if (!ui.all && n != ui.cl)
            continue;
        s->steps[n] = (uint8_t)(on ? s->steps[n] | 1u << i : s->steps[n] & ~(1u << i));
        if (on && !s->depth[n]) {
            s->depth[n] = 127;
            eng.edit[n].on = 1;
        }
    }
    ui.dirty = 1;
    ui.redraw = 1;
    put_n(t, (int32_t)i + 1);
    if (ann_on())
        ann_say(on ? "HIT ON STEP " : "NO HIT ON STEP ", t, ANN_NOW);
}

static void scene_key(uint32_t i)                /* an upper white key went down */
{
    uint32_t j;
    if (ui.saving) {
        ui.save_key = (uint8_t)(i + 1u);
        ui.save_at = plat_ms();
        ui.redraw = 1;
        return;
    }
    for (j = 0; j < DRONE_SCENES; j++)
        if (j != i && (ui.keys >> WHITE[8u + j] & 1u))
            break;                               /* another scene key is held: halfway between the two */
    scene_go(i, j < DRONE_SCENES);
}
