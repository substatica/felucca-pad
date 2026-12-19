/* SPDX-License-Identifier: GPL-3.0-only */
/* The Pocket as the FM-1's pads (src/pocket.c, pocket_pads.c, pocket_in.c) with the real UI, USB queues, sequencer and
 * voices. POCKET_IN=file: a real Pocket's answer (F0 .. F7) instead of the one made here; POCKET_OUT=file: what was sent. */
#define FELUCCA_OTA 1                           /* (usb.c: the SysEx queues) */
#define UI_TEST_NO_MAIN 1
#include "ui_test.c"
static uint32_t ota_now_ms(void) { return fm1_ms; }
static uint32_t waited;
static void ota_idle(void) { fm1_ms++; waited++; }
#include "../firmware/src/pocket.c"

static uint8_t answer[256], rgb[17][3], wire[4096];
static uint32_t answer_n, sent_bytes, asks, menus, lights, bad_msg;
static FILE *out;

static int ck(const char *what, int ok) { printf("pocket: %-84s %s\n", what, ok ? "ok" : "FAIL"); return !ok; }
static void receive(const uint8_t *p, uint32_t n)
{
    const uint8_t *f;
    uint32_t i;
    for (i = 0; i < n; i++)
        sysex_byte(p[i]);
    while (ota_frame_get(&f, &n)) {
        pocket_frame(f, n);
        ota_frame_done();
    }
}
/* takes what the FM-1 sent, as the Pocket would */
static void take(void)
{
    uint32_t i, k, a = 0, w = 0;
    while (so_r != so_w) {
        uint32_t p = sx_out_q[so_r++ % SXQ], cin = p & 15u, n = cin == 4u || cin == 7u ? 3u : cin == 6u ? 2u : 1u;
        for (i = 0; i < n && w < sizeof wire; i++)
            wire[w++] = (uint8_t)(p >> (8u * (i + 1u)));
    }
    if (out)
        fwrite(wire, 1, w, out);
    sent_bytes += w;
    for (i = 0; i < w; i++) {
        const uint8_t *m = wire + a;
        if (wire[i] != 0xF7)
            continue;
        if (m[0] != 0xF0 || m[1] != 0x7D || m[2] != 0x50 || m[3] != 0x50)
            bad_msg++;
        else if (m[4] == 1)
            asks++;
        else if (m[4] == 4 && i - a == 7u && !m[5] && !m[6])
            menus++;
        else if (m[4] == 6 && (i - a - 5u) % 4u == 0) {
            lights++;
            for (k = a + 5u; k < i; k += 4u)
                if (wire[k] >= 1 && wire[k] <= 16)
                    memcpy(rgb[wire[k]], wire + k + 1, 3);
                else
                    bad_msg++;
        } else
            bad_msg++;
        a = i + 1u;
    }
    bad_msg += a != w;
}
static void run(uint32_t n)                     /* UI frames, with the sound's blocks between them */
{
    uint32_t b;
    while (n--) {
        pocket_service();
        frame();
        take();
        for (b = 0; b < 705u; b += CTL)
            events_block(CTL);
    }
}
static void midi(uint32_t st, uint32_t d1, uint32_t d2, uint32_t source)
{
    midi_enqueue(st >> 4 | st << 8 | d1 << 16 | d2 << 24, source);
    events_block(CTL);
}
/* pad 1..16 of the preset in use */
static void down(uint32_t pad, uint32_t vel) { midi(0x90u | pk.ch[pk.preset], pk.note[pk.preset][pad - 1u], vel, 1); }
static void up(uint32_t pad) { midi(0x80u | pk.ch[pk.preset], pk.note[pk.preset][pad - 1u], 0, 1); }
static void tap(uint32_t pad) { down(pad, 100); run(2); up(pad); run(2); }
static int is_white(uint32_t pad) { return rgb[pad][0] && rgb[pad][0] == rgb[pad][1] && rgb[pad][1] == rgb[pad][2]; }
static uint32_t level(uint32_t pad) { return rgb[pad][0]; }      /* (its colour is orange) */
static int32_t sounding(const track_t *t)                          /* the lowest note held, -1 none */
{
    int32_t i, n = -1;
    for (i = 0; i < (int32_t)NVOICE; i++)
        if (t->v[i].active && t->v[i].gate && (n < 0 || t->v[i].note < n))
            n = t->v[i].note;
    return n;
}
static int32_t plays(uint32_t pad)
{
    int32_t n;
    down(pad, 100);
    n = sounding(TSEL);
    up(pad);
    return n;
}
static void make_answer(void)
{
    static const uint8_t head[] = {0xF0, 0x7D, 0x50, 0x50, 0x41, 6, 0, 16, 0, 0};
    const char *file = getenv("POCKET_IN");
    FILE *f = file ? fopen(file, "rb") : 0;
    uint32_t i, k, n = sizeof head + 12u;
    if (f) {
        answer_n = (uint32_t)fread(answer, 1, sizeof answer, f);
        fclose(f);
        return;
    }
    memcpy(answer, head, sizeof head);
    answer[10] = 127; answer[11] = 40;          /* preset 1 orange, 2 green */
    answer[14] = 127;
    for (i = 0; i < 4u; i++) {
        answer[n++] = (uint8_t)i;
        answer[n++] = 1; answer[n++] = 20; answer[n++] = 127;
        for (k = 0; k < 16u; k++)
            answer[n++] = (uint8_t)(36u + k);
    }
    answer[n++] = 0;
    answer[n++] = 0xF7;
    answer_n = n;
}
static void start(int attached)
{
    ui_power_on();
    memset(&pk, 0, sizeof pk); pk.hit_r = pk_hit_w; pk_ch = 0xFF; pk_on = pk_lane = 0;
    so_r = so_w = 0; sx_collect = sx_busy = 0;
    usb.config = 1; usb.suspended = 0; midi_links++;
    asks = menus = lights = sent_bytes = bad_msg = waited = 0;
    memset(rgb, 0, sizeof rgb);
    run(40);
    if (attached) {
        receive(answer, answer_n);
        run(2);
    }
}
static void grid_page(uint32_t sel) { track_select(sel); go_page(GR_ROLL); run(2); }

static int no_pocket(void)
{
    int bad = 0;
    start(0);
    run(600);
    bad += ck("no Pocket: it is asked for a few times, then nothing is sent", asks == PK_ASKS && sent_bytes == 6u * PK_ASKS);
    song.g[G_ROUTE] = 1; song.sel = 1;
    midi(0x90, 60, 100, 1);
    bad += ck("no Pocket: USB notes are ordinary MIDI", sounding(&trk[1]) == 60);
    midi(0x80, 60, 0, 1);
    return bad;
}
static int play(void)
{
    uint32_t i, n, other;
    int bad = 0;
    start(1);
    bad += ck("the Pocket is found; its preset menu is turned off, once", pk.on && pk_ch == pk.ch[pk.preset] && menus == 1);
    bad += ck("all 16 pads are lit", lights >= 1 && level(1) && level(16));
    n = sent_bytes; run(100);
    bad += ck("nothing is sent while nothing changes", sent_bytes == n);

    bad += ck("it starts on a melodic track", !drum_track(TSEL));
    TSEL->p[P_SCALE] = 1; TSEL->p[P_ROOT] = 0;
    bad += ck("the pads are the track's scale: C major from C3", plays(1) == 48 && plays(2) == 50 && plays(3) == 52 && plays(8) == 60 && plays(16) == 74);
    run(20);
    bad += ck("its roots are brighter", level(1) > level(2) && level(1) == level(8) && level(8) == level(15) && level(2) == level(3));
    TSEL->p[P_ROOT] = 2; song.octave = 1; run(20);
    bad += ck("ROOT and the octave buttons move them", plays(1) == 62 && plays(8) == 74);
    TSEL->p[P_SCALE] = 0; song.octave = 0; TSEL->p[P_ROOT] = 0;
    bad += ck("SCL CHR: semitones", plays(2) == 49 && plays(16) == 63);
    song.octave = 3; TSEL->p[P_TRANS] = 24; TSEL->p[P_SCALE] = 5; run(2);
    run(20);
    for (i = 1, other = n = 0; i <= 16u; i++) { uint32_t lit = level(i) != 0; n += !lit; other += (plays(i) >= 0) != lit; }
    bad += ck("past MIDI's last note: dark and silent", n && n < 16u && !other);
    song.octave = 0; TSEL->p[P_TRANS] = 0; TSEL->p[P_SCALE] = 1; run(20);

    n = level(3);
    down(3, 100); run(1);
    bad += ck("a note is white", is_white(3) && !is_white(4));
    run(60);
    bad += ck(".. for as long as it sounds", is_white(3));
    up(3); run(30);
    bad += ck(".. then the pad's colour again", !is_white(3) && level(3) == n);
    for (i = 0; i <= 5u; i++) {
        song.g[G_ROUTE] = (int16_t)i; events_block(CTL);
        track_select(2); bad += plays(1) < 0 ? ck("every MIDI IN setting", 0) : 0; track_select(0);
    }
    song.g[G_ROUTE] = 1;
    down(1, 100); track_select(1); up(1);
    bad += ck("a pad held while another track is selected ends where it began", sounding(&trk[0]) < 0 && !midi_owners[0]);
    bad += ck(".. and the pads play the new one", plays(1) >= 0);
    track_select(0);
    down(1, 100); midi(0xA0, 36, 90, 1); down(2, 100); midi(0xA0, 37, 40, 1);
    bad += ck("pressure is the track's AT: the hardest pad", trk[0].at == 90);
    up(1); bad += ck(".. then the other one", trk[0].at == 40);
    up(2); bad += ck(".. then none", trk[0].at == 0 && sounding(TSEL) < 0);
    midi(0x90, 60, 100, 2);
    bad += ck("TRS MIDI is not the pads", sounding(TSEL) == 60);
    midi(0x80, 60, 0, 2);
    down(1, 100); usb.suspended = 1; run(2);
    bad += ck("unplugged: a held note ends", sounding(TSEL) < 0 && !pk.on && pk_ch == 0xFF);
    usb.suspended = 0; midi_links++; run(40); receive(answer, answer_n); run(2);
    bad += ck("plugged in again: found, the menu off again, lit", pk.on && menus == 2 && pk.lit);
    return bad + ck("no malformed message, and it never waited", !bad_msg && !waited);
}
static int drums(void)
{
    uint32_t i, idle, kick = 0, bell = 0, snare = 0;
    int bad = 0;
    start(1);
    track_select(3); run(2);
    bad += ck("a DRUM track: the pads are its kit", drum_track(TSEL) && plays(1) == 36 && plays(7) == 42 && plays(16) == 51);
    run(30); idle = level(3);
    for (i = 2; i <= 16u; i++) if (memcmp(rgb[i], rgb[1], 3)) idle = 0;
    bad += ck("all in one colour", idle);
    for (i = 0; i < NSTEP; i++) step_clear(&TSEL->step[i]);
    grid_hit(TSEL, 0, 0, 1); grid_hit(TSEL, 4, 7, 1);   /* KICK; BELL, whose note no pad has */
    TSEL->p[P_SLEN] = 16; TSEL->seq_active = 1; transport_req = 1;
    for (i = 0; i < 250u; i++) { run(1); kick += is_white(1); bell += is_white(14); snare += is_white(3); }
    bad += ck("the pattern's drums flash, and only those", kick && bell && !snare);
    drum_mute[3] = 2; run(15);
    bad += ck("a muted lane is faint and does not flash", level(3) < idle && level(3));
    down(3, 100); run(1); bad += ck(".. when hit", !is_white(3)); up(3);
    track_select(0); run(15); kick = 0;
    for (i = 0; i < 150u; i++) { run(1); kick += is_white(1); }
    bad += ck("the lights are the selected track's only", !kick);
    transport_req = 2; run(2);
    return bad;
}
static uint32_t hits_in(const track_t *t)      /* the steps holding a hit or a note */
{
    uint32_t i, n = 0;
    for (i = 0; i < NSTEP; i++)
        n += t->step[i].time == ST_NOTE && (t->step[i].hit || t->step[i].n);
    return n;
}
static int record(void)                         /* live recording (REC, playing) on a DRUM track: the pads' hits, grid or not */
{
    uint32_t i;
    int bad = 0;
    track_t *t = &trk[3];
    start(1);
    for (i = 0; i < NSTEP; i++) step_clear(&t->step[i]);
    t->p[P_SLEN] = 16;
    track_select(3); go_page(GR_SCALE); run(2);
    song.rec = 1u << 3; transport_req = 1; run(5);
    tap(1); run(20); tap(3); run(20);
    bad += ck("armed and playing: the pads' hits are recorded", song.playing && hits_in(t) >= 2u);
    for (i = 0; i < NSTEP; i++) step_clear(&t->step[i]);
    grid_page(3); run(2);
    bad += ck(".. on the grid too", grid_on() && plays(3) == 38 && (run(20), tap(1), run(20), hits_in(t) >= 2u));
    transport_req = 2; run(3); song.rec = 0;
    for (i = 0; i < NSTEP; i++) step_clear(&t->step[i]);
    bad += ck("not recording: they play, and nothing is written", plays(3) == 38 && (run(3), !hits_in(t)));
    return bad;
}
static void key(uint32_t k, int down)           /* an FM-1 key */
{
    fm1_in.notes = host_notes = down ? 1u << k : 0u;
    run(2);
}
static int grid(void)
{
    uint32_t i, k, l3, l7, n;
    int bad = 0;
    track_t *t = &trk[3];
    start(1);
    for (i = 0; i < NSTEP; i++) step_clear(&t->step[i]);
    t->p[P_SLEN] = 16; t->p[P_SQNT] = 1;
    grid_page(3); ui.lane = 0; run(2);
    bad += ck("the DRUM grid is open", grid_on() && song.grid == 1u);
    l3 = drum_lane(38); l7 = drum_lane(42);
    n = level(3);
    bad += ck("a pad plays its drum", plays(3) == 38);
    run(3);
    bad += ck(".. and selects its lane, and sets no step", ui.lane == l3 && !hits_in(t));
    run(30);
    for (i = 1, n = 0; i <= 16u; i++) n += level(i) > level(1) && drum_lane(pk.note[pk.preset][i - 1u]) == l3;
    bad += ck(".. whose pads are brighter", level(3) > level(1) && n >= 1u && l3 != drum_lane(36));
    tap(7); run(30);
    bad += ck("another pad: its lane", ui.lane == l7 && level(7) > level(3));
    for (k = 0; k < 27u && (key_black(k) || key_place(k) != 4u); k++) ;
    key(k, 1); key(k, 0);
    bad += ck("a white key sets the step, in the pad's lane", t->step[4].hit == 1u << l7);
    for (k = 0; k < 27u && !(key_black(k) && key_place(k) == 0u); k++) ;
    key(k, 1); key(k, 0);
    bad += ck("a lane key still selects its lane", ui.lane == 0u);
    go_page(GR_SCALE); run(2); tap(3); run(2);
    bad += ck("another page: the pads play, the lane stays", song.grid != 1u && plays(1) == 36 && ui.lane == 0u);
    grid_page(3); ui.menu = 1; run(2); tap(3); run(2);
    bad += ck("the menu over the grid: no lane", ui.lane == 0u); ui.menu = 0;
    grid_page(0);
    bad += ck("a melodic track's STEP page: the pads play", song.grid != 1u && plays(1) >= 0);
    for (i = 0; i < NSTEP; i++) step_clear(&t->step[i]);
    return bad + ck("no malformed message, and it never waited", !bad_msg && !waited);
}
static int other_preset(void)
{
    static const uint8_t TO_2[] = {0xF0, 0x7D, 0x50, 0x50, 0x43, 1, 1, 0xF7};
    int bad = 0;
    start(1);
    receive(TO_2, sizeof TO_2); run(2);
    bad += ck("another preset of the Pocket: its channel, in its colour", pk_ch == pk.ch[1] && plays(1) >= 0 &&
                 !rgb[1][0] == !answer[13] && !rgb[1][1] == !answer[14] && !rgb[1][2] == !answer[15] && memcmp(answer + 10, answer + 13, 3));
    return bad;
}
static int damage(void)
{
    uint32_t i, k, r = 1;
    int bad = 0;
    start(0);
    for (i = 8; i < answer_n; i++) {            /* every cut of the answer */
        uint8_t c[256];
        memcpy(c, answer, i); c[i - 1u] = 0xF7; receive(c, i);
        if (i < answer_n - 1u && pk.on) break;
    }
    bad += ck("an answer cut short is ignored", i == answer_n);
    start(1);
    for (i = 0; i < 6000u; i++) {               /* any frames, notes, pages and tracks: no crash (ASan) */
        uint8_t c[200];
        uint32_t n;
        r ^= r << 13; r ^= r >> 17; r ^= r << 5;
        n = 6u + r % 190u;
        for (k = 0; k < n; k++) { r ^= r << 13; r ^= r >> 17; r ^= r << 5; c[k] = (uint8_t)(r & 127u); }
        c[0] = 0xF0; c[1] = 0x7D; c[2] = c[3] = 0x50; c[n - 1u] = 0xF7;
        if (i & 1u) { c[4] = 0x41; c[5] = 6; } else if (i & 2u) c[4] = 0x43;
        if (!(i % 16u)) receive(c, n);
        midi((r >> 8 & 0x30u) + 0x80u + (pk_ch & 15u), c[10 % n], c[11 % n] & 127u, 1);
        if (!(i % 64u)) { if (r & 1u) go_page(GR_ROLL); else go_page(GR_SCALE); track_select(r >> 5 & 3u); }
        if (!(i % 500u)) transport_req = 1;
        run(1);
    }
    bad += ck("random frames, notes, pages and tracks", !bad_msg && pk.preset < 4u);
    start(1); so_w = so_r + SXQ; i = fm1_ms; pk.lit = 0; pocket_service();
    bad += ck("a full queue: it never waits", fm1_ms == i && so_w - so_r == SXQ);
    so_r = so_w;
    return bad;
}

int main(void)
{
    const char *f = getenv("POCKET_OUT");
    int bad;
    make_answer();
    if (f) {                                    /* for a real Pocket (or its simulator): found, a hit, the grid, a step */
        out = fopen(f, "wb");
        start(1); track_select(3); run(2); tap(3); run(30);
        for (bad = 0; bad < (int)NSTEP; bad++) step_clear(&trk[3].step[bad]);
        grid_page(3); ui.lane = 0; run(2); tap(1); tap(6);
        fclose(out);
        return 0;
    }
    bad = no_pocket() + play() + drums() + record() + grid() + other_preset() + damage();
    printf("%s\n", bad ? "POCKET TEST FAILED" : "pocket test passed");
    return bad != 0;
}
