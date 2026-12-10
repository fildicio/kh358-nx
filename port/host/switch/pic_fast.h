/* pic_fast and pic_probe (settings.ini): the picture's choices onescreen_deko3d.c makes on the CPU, plain C so
 * tools/tests/pic_fast_test.c checks them on the host.
 *
 * pic_fast: the full tiles (hd_pic_split's rest) drawn by onescreen_rest.comp, not the generated onescreen.comp.
 * pic_probe: a full barrier and a timestamp after each of the picture's three dispatches, so its GPU time splits
 * into the plain tiles (lean), the walked ones, the rest, and the end's barrier. */
#ifndef KHDAYS_PIC_FAST_H
#define KHDAYS_PIC_FAST_H

#include <stdint.h>

#include "lever.h" /* the ab levers' one turn helper: the off|on|ab truth table and turns */

#define KHDAYS_PIC_TURN 300 /* ab: pictures a turn */

/* The stamps block's 16-byte reports ({value, timestamp}, the timestamp the second word), by byte offset: the
 * picture's start and end (as before), then pic_probe's three after the lean, walk and rest dispatches. */
enum {
    KHDAYS_PIC_AT_START = 0,
    KHDAYS_PIC_AT_END = 16,
    KHDAYS_PIC_AT_LEAN = 32,
    KHDAYS_PIC_AT_WALK = 48,
    KHDAYS_PIC_AT_REST = 64,
    KHDAYS_PIC_STAMP_BYTES = 80, /* with pic_probe; 32 without */
};

/* pic_fast's way for this picture: 0 off, 1 on, 2 ab (`turn` this turn's: 1 on). `ready`: the shader loaded. */
static inline int khdays_pic_fast_active(int setting, int turn, int ready)
{
#ifdef PIC_FAST_SABOTAGE
    (void)turn;
    return ready && setting != 0;
#else
    return ready && khdays_lever_active(setting, turn);
#endif
}

/* The turn after `pictures` pictures of this one: it flips every KHDAYS_PIC_TURN. */
static inline int khdays_pic_next_turn(int turn, uint32_t pictures)
{
    return khdays_lever_next_turn(turn, pictures, KHDAYS_PIC_TURN);
}

/* pic_probe: the picture's GPU ticks split from its stamps block (as 64-bit words: the timestamp of the report at
 * byte b is word b / 8 + 1) into lean, walk, rest and the end's barrier. 0: a stamp missing (0) or out of order
 * (the picture not one frame's), parts untouched. The four add up to the picture's end minus its start. */
static inline int khdays_pic_probe_parts(const uint64_t *words, uint64_t parts[4])
{
    const uint64_t start = words[KHDAYS_PIC_AT_START / 8 + 1], lean = words[KHDAYS_PIC_AT_LEAN / 8 + 1];
    const uint64_t walk = words[KHDAYS_PIC_AT_WALK / 8 + 1], rest = words[KHDAYS_PIC_AT_REST / 8 + 1];
    const uint64_t end = words[KHDAYS_PIC_AT_END / 8 + 1];
    if (start == 0 || lean < start || walk < lean || rest < walk || end < rest) {
        return 0;
    }
    parts[0] = lean - start;
    parts[1] = walk - lean;
#ifdef PIC_FAST_SABOTAGE
    parts[2] = rest - start;
#else
    parts[2] = rest - walk;
#endif
    parts[3] = end - rest;
    return 1;
}

#endif /* KHDAYS_PIC_FAST_H */
