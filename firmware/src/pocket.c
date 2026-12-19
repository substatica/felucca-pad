/* SPDX-License-Identifier: GPL-3.0-only */
/*
 * felucca-pad: the SMC-PAD Pocket as the FM-1's pads. This file is the main loop's half.
 *
 * An example of an FM-1 firmware supporting the SMC-PAD Pocket (M-VAVE SMC-PAD Pocket or Donner Starrypad Mini)
 * running the SMC-PAD Pocket FM firmware. That firmware makes the Pocket a USB host, so the Pocket and the FM-1 are
 * joined by one USB cable: the Pocket is the host and the FM-1 its USB MIDI device. To the FM-1 it looks just like a
 * computer that sends notes. Its protocol is in SMC-PAD Pocket FM's docs/FM1.md.
 *
 * Without any of this, the Pocket's pads already send notes and aftertouch on their preset's channel. They play
 * whatever track that channel reaches. This code does more:
 *
 *   - It finds out that a Pocket is attached and reads its presets: the MIDI channel and the 16 notes of each.
 *   - The pads always play the selected track (pocket_pads.c), whatever MIDI channel settings Felucca has.
 *     On a DRUM track each pad plays its own drum. On a melodic track the pads play the track's scale upwards.
 *   - On the DRUM grid, a pad also selects its drum's lane. The FM-1's white keys stay the steps, as they are linear
 *     and the pads are a 4 x 4 stack.
 *   - The pads' lights show what they would play: the drums of the kit, or the scale with its roots brighter. The
 *     selected lane's pads are brighter on the grid, and a pad flashes white when its note sounds, whether from the
 *     pad, a step, the arpeggiator or a key.
 *   - The Pocket's own preset menu is turned off meanwhile, so that no pad is lost to it. The FM-1 decides.
 *
 * Nothing changes on an FM-1 without a Pocket. The only thing sent is the question "are you a Pocket?" (PK_ASK),
 * eight times at most after each USB connection. Only a Pocket answers it, and anything else ignores an unknown SysEx.
 *
 * Where it hooks into Felucca (each hook is marked "felucca-pad" there):
 *   editor.c    #includes this file. Its ed_service() hands every received SysEx frame to pocket_frame() first.
 *   main.c      calls pocket_service() once per UI frame, before ui_input().
 *   voice.c     #includes pocket_in.c (what the audio ISR shares with this file). trk_note_on() reports notes that
 *               start to pocket_hit(), for the lights.
 *   seq.c       #includes pocket_pads.c (the pads in the audio ISR). events_block() gives USB MIDI to
 *               pocket_event() first, and calls pocket_block() once per audio block. midi_slot() sends a pad's note
 *               to the selected track.
 *   ui_input.c  takes the lane a pad selected on the DRUM grid (pk_lane).
 *
 * Two threads, as everywhere in Felucca: the main loop (this file: SysEx, lights, UI) and the audio ISR
 * (pocket_pads.c: the notes). They share a few bytes (pocket_in.c) and never wait for each other.
 *
 * The SysEx, all in hex: F0 7D 50 50 <command> ... F7. 7D is MIDI's "non-commercial" manufacturer ID, and 50 50 ("PP")
 * tells the Pocket's messages from others with the same ID. What this file sends:
 *   01                 asks for the presets. The answer is 41 <version> <current preset> ... (see PK_* below).
 *   04 <pad> <pad2>    sets what opens the Pocket's preset menu. 00 00 is none: every pad plays. The Pocket keeps
 *                      this only until it is unplugged; the player's own setting stays stored.
 *   06 <pad R G B>...  takes over pads' lights. Pads are 1..16; R, G and B are 0..7F, and 00 00 00 is dark.
 * And what it listens for, besides the answer to 01:
 *   43 <preset> 01     the player picked another preset. (A firmware could also send 03 <preset> to switch presets
 *                      itself; this one leaves that to the player.)
 */
enum { PK_ASK = 1, PK_PRESET = 3, PK_MENU = 4, PK_LIGHT = 6, PK_ANSWER = 0x40 };   /* an answer: the command | 40 */
#define PK_PADS 16u
#define PK_VERSION 5u                           /* the oldest answer to PK_ASK we can read. Later versions only add
                                                 * to its end (6 adds a second menu pad), so any newer one is fine */
/* The answer to PK_ASK, by its place in the frame f[] that pocket_frame() gets (the bytes between F0 and F7):
 *   f[0..2]  7D 50 50
 *   f[3]     41 (PK_ANSWER | PK_ASK)
 *   f[4]     its version
 *   f[5]     the current preset, 0..3
 *   f[6..8]  the menu pad, the screen saver and its delay (not used here)
 *   f[9..20] the palette: R G B for each of the four presets, the colour its pads have
 *   f[21..]  four presets of 20 bytes: channel 0..15, aftertouch mode, softest and hardest velocity, then the notes of
 *            pads 1..16 (pad 1 is bottom left, 16 top right) */
#define PK_COLOUR_AT 9u
#define PK_PRESETS_AT 21u
#define PK_PRESET_SIZE 20u
#define PK_ASKS 8u                              /* the question, at most this many times after each connection... */
#define PK_ASK_MS 500u                          /* ...this far apart: 4 s in all, then we stay quiet */
#define PK_BRIGHT_MS 90u                        /* a pad whose note started is white this long... */
#define PK_FADE_MS 80u                          /* ...then this long in its colour, brighter, then back to rest */

/* The lights a pad can have, darkest first. PK_LEVEL is each one's brightness, out of 127 as the Pocket takes it. The
 * light is roughly the square of the number: half the number gives a quarter of the light. The coloured levels scale
 * the preset's colour (pk.rgb); PKL_WHITE and above are white whatever the preset. */
enum {
    PKL_OFF,                                    /* a pad that plays nothing (past MIDI's last note) */
    PKL_FAINT,                                  /* its track or its drum lane is muted */
    PKL_DIM,                                    /* a note of the scale */
    PKL_IDLE,                                   /* a drum */
    PKL_ROOT,                                   /* the scale's root, in every octave */
    PKL_LANE,                                   /* on the DRUM grid: a drum of the selected lane */
    PKL_FADE,                                   /* just after a hit */
    PKL_WHITE, PKL_HIT = PKL_WHITE,             /* its note started */
    PKL_HARD                                    /* its note started, at a velocity over 110 */
};
static const uint8_t PK_LEVEL[] = {0, 32, 44, 50, 68, 98, 98, /* white: */ 72, 100};

/* What the main loop knows about the Pocket */
static struct {
    uint32_t link, ask_ms;                      /* the USB connection we last asked on (midi_out_link()), and when */
    uint8_t asks, on, menu_off, lit;            /* questions sent; a Pocket answered; its menu is turned off; it
                                                 * shows our lights (0: send them all again) */
    uint8_t preset, sel;                        /* its current preset; the track the lights were made for */
    uint8_t ch[4], note[4][PK_PADS], rgb[4][3]; /* each preset's channel, the notes of its pads, and its colour */
    uint8_t sent[PK_PADS];                      /* the light each pad was last sent (PKL_*), 0xFF unknown */
    uint8_t hard[PK_PADS];                      /* its last hit was hard (PKL_HARD) */
    uint32_t hit_ms[PK_PADS];                   /* fm1_ms | 1 when its note last started or still sounded, 0 none */
    uint32_t hit_r;                             /* how far we have read pocket_in.c's ring of notes */
} pk;

/* 1 when a Pocket could be attached: the FM-1 is a USB device and a host has configured it. On builds with USB host
 * mode the FM-1 can be the host itself, and then no Pocket can be its host. */
static int pocket_link(void)
{
#if FELUCCA_USB_HOST
    if (uh.on)                                  /* the FM-1 is the host: no Pocket there */
        return 0;
#endif
    return usb.config && !usb.suspended;
}

/* Sends F0 7D 50 50 <cmd> <p[0..n-1]> F7; 1 when it went out. Up to 64 bytes after the command: the lights of all 16
 * pads. ota_wire_send() would wait for room in the SysEx queue (SXQ packets of 3 bytes), and the UI must not wait, so
 * this sends only when the whole message fits now. Otherwise it returns 0, and the caller tries again the next frame. */
static int pocket_send(uint32_t cmd, const uint8_t *p, uint32_t n)
{
    uint8_t m[4 + 4 * PK_PADS + 1 + 1];
    uint32_t i;
    if (5u + n > sizeof m || SXQ - (so_w - so_r) < (5u + n + 2u) / 3u)
        return 0;
    m[0] = 0xF0; m[1] = 0x7D; m[2] = m[3] = 0x50;
    m[4] = (uint8_t)cmd;
    for (i = 0; i < n; i++)
        m[5u + i] = p[i];
    m[5u + n] = 0xF7;
    return !ota_wire_send(m, 6u + n);           /* (0 is success there) */
}

/* Tells the audio ISR which channel and notes the pads send: those of the Pocket's current preset, or none (pk_ch 0xFF)
 * while there is no Pocket. pocket_event() in the ISR reads them, so pk_ch goes to 0xFF while the notes change: the ISR
 * then ignores pads rather than read the new notes with the old channel. RING_PUBLISH() keeps the compiler from
 * reordering these stores. */
static void pocket_route(void)
{
    uint32_t i = 0, ch = pk.on ? pk.ch[pk.preset] : 0xFFu;
    while (i < PK_PADS && pk_note[i] == pk.note[pk.preset][i])
        i++;
    if (pk_ch == ch && (!pk.on || i == PK_PADS))
        return;                                 /* nothing changed */
    pk_ch = 0xFF;                               /* (never the new notes on the old channel) */
    RING_PUBLISH();
    memcpy(pk_note, pk.note[pk.preset], sizeof pk_note);
    RING_PUBLISH();
    pk_ch = (uint8_t)ch;
}

/* A SysEx frame the FM-1 received: f[] holds the bytes between F0 and F7. Returns 1 if it is the Pocket's, so that
 * editor.c does not take it for its own; 0 for anything else. Every length is checked first: a damaged or short frame
 * changes nothing. */
static int pocket_frame(const uint8_t *f, uint32_t n)
{
    uint32_t i, k;
    if (n < 4u || f[0] != 0x7D || f[1] != 0x50 || f[2] != 0x50)
        return 0;
    if (f[3] == (PK_ANSWER | PK_ASK) && n >= PK_PRESETS_AT + 4u * PK_PRESET_SIZE && f[4] >= PK_VERSION) {
        /* the answer to PK_ASK: a Pocket is attached. Its presets... */
        for (i = 0; i < 4u; i++) {
            const uint8_t *p = f + PK_PRESETS_AT + i * PK_PRESET_SIZE;
            pk.ch[i] = p[0] & 15u;
            for (k = 0; k < PK_PADS; k++)
                pk.note[i][k] = p[4u + k];      /* (after channel, aftertouch and the two velocities) */
        }
        /* ...their colours, and which one it plays */
        for (i = 0; i < 4u; i++)
            for (k = 0; k < 3u; k++)
                pk.rgb[i][k] = f[PK_COLOUR_AT + 3u * i + k];
        pk.preset = f[5] & 3u;
        if (!pk.on)
            ui_message("PADS READY");
        pk.lit = pk.menu_off = 0;               /* a Pocket that answers again was plugged in again: it forgot our
                                                 * lights and menu setting, so send both again */
        pk.on = 1;
    } else if (f[3] == (PK_ANSWER | PK_PRESET) && n >= 6u && f[5]) {
        /* 43 <preset> 01: the player picked another preset */
        pk.preset = f[4] & 3u;
        pk.lit = 0;                             /* (another colour: send every light again) */
    }
    return 1;                                   /* (any other Pocket message: ours, and ignored) */
}

/* Asks "are you a Pocket?" after each new USB connection: the first time half a second after it, then every half
 * second, until one answers or PK_ASKS were sent. midi_out_link() counts the connections, so a new one, even to
 * another host, starts it again. */
static void pocket_ask(void)
{
    if (pk.link != midi_out_link()) {
        pk.link = midi_out_link();
        pk.on = pk.asks = 0;
        pk.ask_ms = fm1_ms;                     /* (the first one half a second after the connection) */
    }
    if (!pk.on && pk.asks < PK_ASKS && fm1_ms - pk.ask_ms >= PK_ASK_MS && pocket_send(PK_ASK, 0, 0)) {
        pk.asks++;
        pk.ask_ms = fm1_ms;
    }
}

/* Marks the pads whose notes started since the last frame, from pocket_in.c's ring (written by the audio ISR), and
 * keeps marked those whose notes still sound. note[i]: what pad i plays now. A note that no pad has, such as a drum of
 * another kit piece, lights every pad of its drum lane instead. The ring holds PK_HITS notes; if more came, only the
 * last PK_HITS count. */
static void pocket_hits(const track_t *t, const uint8_t *note)
{
    uint32_t w = pk_hit_w, i, j, exact, drum = (uint32_t)drum_track(t), now = fm1_ms | 1u;
    if (w - pk.hit_r > PK_HITS)
        pk.hit_r = w - PK_HITS;
    for (; pk.hit_r != w; pk.hit_r++) {
        uint32_t x = pk_hit_note[pk.hit_r % PK_HITS], vel = pk_hit_vel[pk.hit_r % PK_HITS];
        for (i = exact = 0; i < PK_PADS; i++)
            exact |= note[i] == x;              /* does a pad play exactly this note? */
        for (i = 0; i < PK_PADS; i++)
            if (exact ? note[i] == x : drum && drum_lane(note[i]) == drum_lane(x)) {
                pk.hit_ms[i] = now;
                pk.hard[i] = vel > 110u;
            }
    }
    /* a melodic note held on (a key, a long step): its pad stays lit as long as one of the track's voices plays it.
     * Drums are short, so they only flash. */
    for (j = 0; !drum && j < NVOICE; j++)
        for (i = 0; i < PK_PADS; i++)
            if (t->v[j].active && t->v[j].gate && t->v[j].note == note[i] && pk.hit_ms[i])
                pk.hit_ms[i] = now;
}

/* The light each pad should have now (want[i], a PKL_*), for track t, the selected one. A DRUM track shows its kit; on
 * the DRUM grid (song.grid 1) the drums of the selected lane (ui.lane) are brighter. A melodic track shows its scale,
 * with the root brighter. A muted track or drum lane is faint. On top of that, a pad is white for PK_BRIGHT_MS when its
 * note starts, then brighter in its colour for PK_FADE_MS. */
static void pocket_show_notes(const track_t *t, uint8_t *want)
{
    uint32_t i, drum = (uint32_t)drum_track(t), lane = drum && song.grid == 1u ? ui.lane : NLANE;   /* NLANE: none */
    uint8_t note[PK_PADS];
    for (i = 0; i < PK_PADS; i++)
        note[i] = (uint8_t)pocket_note(t, i);   /* (the same as the audio ISR plays: pocket_pads.c) */
    pocket_hits(t, note);
    for (i = 0; i < PK_PADS; i++) {
        uint32_t age = (fm1_ms | 1u) - pk.hit_ms[i];
        if (pk.hit_ms[i] && age >= PK_BRIGHT_MS + PK_FADE_MS)
            pk.hit_ms[i] = 0;                   /* its flash is over */
        if (note[i] == KB_SILENT)
            want[i] = PKL_OFF;
        else if (t->p[P_MUTE] || (drum && (drum_mute[trk_index(t) % NPART] >> drum_lane(note[i])) & 1u))
            want[i] = PKL_FAINT;
        else if (pk.hit_ms[i])
            want[i] = age >= PK_BRIGHT_MS ? PKL_FADE : pk.hard[i] ? PKL_HARD : PKL_HIT;
        else if (drum)
            want[i] = drum_lane(note[i]) == lane ? PKL_LANE : PKL_IDLE;
        else                                    /* (+ 240: never negative before the % 12) */
            want[i] = (note[i] - t->p[P_ROOT] - t->p[P_TRANS] + 240) % 12 ? PKL_DIM : PKL_ROOT;
    }
}

/* Sends the lights that changed since the last time, all in one PK_LIGHT message: 06 <pad R G B> ... Each frame changes
 * only a few, so the message stays short. A light that did not go out (the queue was full) is sent the next frame. */
static void pocket_lights(const uint8_t *want)
{
    uint8_t m[4 * PK_PADS];
    uint32_t i, k, n = 0;
    if (!pk.lit)
        memset(pk.sent, 0xFF, sizeof pk.sent);  /* (unknown: all of them, then) */
    for (i = 0; i < PK_PADS; i++) {
        uint32_t l = PK_LEVEL[want[i]];
        if (want[i] == pk.sent[i])
            continue;
        m[n++] = (uint8_t)(i + 1u);             /* pads are 1..16 there (0 would be all of them) */
        for (k = 0; k < 3u; k++)                /* white, or the preset's colour scaled to the level, rounded */
            m[n++] = (uint8_t)(want[i] >= PKL_WHITE ? l : (pk.rgb[pk.preset][k] * l + 63u) / 127u);
    }
    if (n && pocket_send(PK_LIGHT, m, n)) {
        memcpy(pk.sent, want, sizeof pk.sent);
        pk.lit = 1;
    }
}

/* Once per UI frame, from main.c: look for a Pocket, keep the pads' notes in step with its preset, turn its menu off
 * once, and send its lights. Everything is sent as it fits, never waited for. */
static void pocket_service(void)
{
    static const uint8_t NO_MENU[2] = {0, 0};
    uint8_t want[PK_PADS];
    if (!pocket_link()) {                       /* unplugged: start again when plugged in */
        pk.on = pk.asks = 0;
        pk.ask_ms = fm1_ms;
    } else
        pocket_ask();
    pocket_route();
    if (!pk.on)
        return;
    if (!pk.menu_off)                           /* the Pocket forgets this when unplugged: the player's own menu
                                                 * setting is back then */
        pk.menu_off = (uint8_t)pocket_send(PK_MENU, NO_MENU, sizeof NO_MENU);
    if (pk.sel != song.sel) {                   /* another track: forget the old one's hits */
        pk.sel = song.sel;
        memset(pk.hit_ms, 0, sizeof pk.hit_ms);
        pk.hit_r = pk_hit_w;
    }
    pocket_show_notes(TSEL, want);
    pocket_lights(want);
}
