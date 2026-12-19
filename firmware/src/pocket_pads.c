/* SPDX-License-Identifier: GPL-3.0-only */
/*
 * felucca-pad: the Pocket's pads in the audio ISR. Included by seq.c, after midi_control.c (midi_note_event).
 *
 * The Pocket sends a note for each pad, on its preset's channel (pk_ch, pk_note: pocket_in.c). Here a pad's note is
 * turned into a note of the selected track instead:
 *   - On a DRUM track, the pad's own note: as the Pocket is made, 36..51, which are drums of the General MIDI kit.
 *   - On an engine with a key map of its own (the slices of a sample), its 16 lowest keys.
 *   - On any other track, the track's scale upwards from its root, as its ROOT, SCALE and the octave buttons set.
 *     With ROOT at C and the octave buttons at 0, the first pad is C3.
 * The note then goes through Felucca's MIDI input as any MIDI note would (midi_note_event), so live recording, chords,
 * the arpeggiator and the mod matrix take the pads just as they take the FM-1's keys.
 *
 * On the DRUM grid (song.grid 1), a pad also selects its drum's lane, as a lane key (a black key) does there, and the
 * FM-1's white keys stay the steps: ui_input.c reads pk_lane.
 *
 * Every pad remembers the note, channel and track it started, so its note-off ends the same note, even if the
 * selected track or the preset changed in between.
 */
static uint16_t pk_on;                          /* one bit per pad: its note is on */
static uint8_t pk_pad_note[16], pk_pad_ch[16], pk_pad_trk[16], pk_press[16];   /* each held pad's note, channel,
                                                 * track and pressure (aftertouch) */
static volatile uint8_t pk_lane;                /* on the grid: the lane (+ 1) of the last pad played, 0 none. Set
                                                 * here, read and cleared by ui_input.c */

/* The note pad i plays on track t; KB_SILENT when that would be outside MIDI's notes. Also called by the main loop
 * (pocket.c), so the lights show what the pads play. */
static __attribute__((noinline)) uint32_t pocket_note(const track_t *t, uint32_t i)
{
    uint32_t mask = scale_mask(t), n = 0;       /* mask: bit k set when the scale has the note k semitones up */
    int32_t x;
    if (drum_track(t))
        return pk_note[i];                      /* the pad's own drum */
    x = kb_engine(t, i);
    if (x >= 0)
        return (uint32_t)x;                     /* the engine's own key map */
    for (;; n++)                                /* n: the semitones up to the scale's i-th note (0 for the first) */
        if ((mask >> (n % 12u)) & 1u && !i--)
            break;
    x = 48 + (int32_t)n + t->p[P_ROOT] + t->p[P_TRANS] + 12 * song.octave;   /* 48: C3 */
    return x >= 0 && x < 128 ? (uint32_t)x : KB_SILENT;
}

/* Pad i is pressed with pressure v (polyphonic aftertouch, or 0 at its release). A track takes one aftertouch: the
 * hardest of its held pads, as with the FM-1's keys (kt_block). */
static void pocket_pressure(uint32_t i, uint32_t v)
{
    uint32_t k, m = 0;
    pk_press[i] = (uint8_t)v;
    for (k = 0; k < 16u; k++)
        if (pk_pad_trk[k] == pk_pad_trk[i] && pk_press[k] > m)
            m = pk_press[k];
    mod_midi(&trk[pk_pad_trk[i]], 0xD0u, m, 0); /* (as channel aftertouch, to the matrix's AT source) */
}

/* Pad i is let go: ends the note it started, if it is still on */
static void pocket_up(uint32_t i)
{
    if (!((pk_on >> i) & 1u))
        return;
    pk_on &= (uint16_t)~(1u << i);
    midi_note_event(pk_pad_ch[i], pk_pad_note[i], 0);
    if (pk_press[i])
        pocket_pressure(i, 0);
}

/* A USB MIDI message (st: its status without the channel, 0x80 note off, 0x90 note on, 0xA0 poly aftertouch, 0xD0
 * channel aftertouch). Returns 1 if it is a pad's and was played here; 0 to leave it to Felucca's MIDI input, as before. */
static __attribute__((noinline)) int pocket_event(uint32_t st, uint32_t ch, uint32_t note, uint32_t v)
{
    uint32_t i, n;
    if (ch != pk_ch)                            /* (no Pocket: pk_ch 0xFF, never a channel) */
        return 0;
    if (st == 0xD0u) {                          /* its aftertouch set to Channel: the pressure is in note */
        mod_midi(TSEL, st, note, 0);
        return 1;
    }
    for (i = 0; i < 16u && pk_note[i] != note; i++)
        ;                                       /* i: the pad that sends this note */
    if (i == 16u || (st != 0x80u && st != 0x90u && st != 0xA0u))
        return 0;
    if (st == 0xA0u) {
        if ((pk_on >> i) & 1u)
            pocket_pressure(i, v);
        return 1;
    }
    pocket_up(i);                               /* a note-off, or a note-on before its note-off: end the old note */
    if (st == 0x80u || !v)                      /* (a note-on with velocity 0 is a note-off too) */
        return 1;
    n = pocket_note(TSEL, i);
    if (n == KB_SILENT)
        return 1;
    if (song.grid == 1u && drum_track(TSEL))
        pk_lane = (uint8_t)(drum_lane(n) + 1u); /* on the DRUM grid: select its lane (ui_input.c) */
    pk_pad_note[i] = (uint8_t)n;
    pk_pad_ch[i] = (uint8_t)ch;
    pk_pad_trk[i] = (uint8_t)song.sel;
    pk_on |= (uint16_t)(1u << i);
    pk_play = 1;                                /* midi_slot() then sends it to the selected track */
    midi_note_event(ch, n, v);
    pk_play = 0;
    return 1;
}

/* Once per audio block (seq.c events_block): once the Pocket is unplugged, no note stays held */
static void pocket_block(void)
{
    uint32_t i;
    if (pk_ch == 0xFFu && pk_on)
        for (i = 0; i < 16u; i++)
            pocket_up(i);
}
