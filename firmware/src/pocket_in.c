/* SPDX-License-Identifier: GPL-3.0-only */
/*
 * felucca-pad: what the Pocket's main-loop half (pocket.c) and its audio-ISR half (pocket_pads.c) share. Included by
 * voice.c, before trk_note_on(), which calls pocket_hit().
 *
 * Each variable here has one writer, so no lock is needed:
 *   pk_ch, pk_note     written by the main loop (pocket_route), read by the ISR. pk_ch is set to 0xFF while pk_note
 *                      changes, so the ISR never matches the new notes against the old channel.
 *   pk_play            set and cleared by the ISR around a pad's note, so that seq.c's midi_slot() sends that note
 *                      to the selected track.
 *   the ring of hits   written by the ISR (pocket_hit), read by the main loop for the lights (pocket_hits). The main
 *                      loop keeps its own read position, and just skips ahead if it falls more than PK_HITS behind.
 */
static volatile uint8_t pk_ch = 0xFF;           /* the channel the pads send on, 0xFF: no Pocket attached */
static uint8_t pk_note[16];                     /* the note each pad sends (pad 1 first), as the Pocket's preset has it */
static uint8_t pk_play;                         /* 1 while a pad's note is being played (seq.c midi_slot) */

/* The notes that started on the selected track, newest at pk_hit_w - 1: what the lights flash for */
#define PK_HITS 32u
static uint8_t pk_hit_note[PK_HITS], pk_hit_vel[PK_HITS];
static volatile uint32_t pk_hit_w;              /* counts up (wrapping only past 2^32): the slot is % PK_HITS */

/* A note starts on track t, from anywhere: a pad, a step, the arpeggiator or a key (voice.c trk_note_on). Only the
 * selected track's notes are kept, and only while a Pocket is attached. */
static void pocket_hit(const track_t *t, uint32_t note, uint32_t vel)
{
    if (pk_ch == 0xFFu || t != &trk[song.sel])
        return;
    pk_hit_note[pk_hit_w % PK_HITS] = (uint8_t)note;
    pk_hit_vel[pk_hit_w % PK_HITS] = (uint8_t)vel;
    __asm__ volatile("" ::: "memory");          /* the slot is written before the count says so */
    pk_hit_w++;
}
