// dos-mister: every attack of Soma's breaks ice blocks, not only his weapon.
//
// The touch-screen patch (dos_no_required_touch_screen_v1.1.ips) lets the weapon break the ice blocks that Balore's
// soul breaks with the stylus: the weapon's attack object runs, each frame, the game's routine that breaks the blocks
// in a rectangle of tiles (021d5210) over its two hitboxes. Soul attacks and the slide are other objects and break
// nothing. Here, once a frame, every hitbox of the player's side that deals damage does the same, on the same
// conditions as the patch's: Balore's soul (ability bit 0) or the flag at 020f740e, and the game's byte at +0x15.
//
// The game's objects, 672 bytes each, start at *0208ac20 + 0x9c10; an object's hitboxes are entry N of the table at
// 0210af18 (20 bytes: two of 10, a type byte, then x1 y1 x2 y2), N being its place among the objects. Byte 0xa4 of an
// object is its side: 1 Soma, 2 and 3 his weapon, 4 a soul's attack, 7 an enemy (seen in a run of 25,000 frames;
// below 7 is taken as the player's). A hitbox's type bit 0 is "deals damage": Soma's second hitbox has it while he
// slides. A block the weapon's own check broke first is gone, so the two do not break anything twice.
//
// DOS_ICE_ANY_ATTACK=0 leaves the patch's behaviour alone.

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GAME_WORD 0x0208ac20u
#define OBJECTS 0x9c10u
#define OBJECT_SIZE 672u
#define OBJECT_COUNT 128u
#define HITBOXES 0x0210af18u
#define ABILITIES 0x36c3eu
#define OTHER_FLAG 0x020f740eu
#define BREAK_BLOCKS 0x021d5210u

// The routine's first words, in overlay 0, which is in memory only while the game is played
static const uint32_t kBreakBlocksStart[3] = {0xe92d4ff0u, 0xe24dd02cu, 0xe58d100cu};

typedef void (*BreakBlocks)(int x, int y, int tilesWide, int tilesHigh, int vx, int vy, int vz);

void dos_ice_blocks_frame(void) {
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("DOS_ICE_ANY_ATTACK");
        on = e == NULL || strcmp(e, "0") != 0;
    }
    if (!on || memcmp((const void *)(uintptr_t)BREAK_BLOCKS, kBreakBlocksStart, sizeof(kBreakBlocksStart)) != 0) {
        return;
    }
    const uint32_t game = *(const volatile uint32_t *)GAME_WORD;
    if (game < 0x02000000u || game >= 0x02400000u || *(const volatile uint8_t *)(uintptr_t)(game + 0x15) == 0) {
        return;
    }
    const int balore = *(const volatile int16_t *)(uintptr_t)(game + ABILITIES) & 1;
    if (!balore && *(const volatile uint8_t *)OTHER_FLAG < 1) {
        return;
    }
    for (uint32_t i = 0; i < OBJECT_COUNT; i++) {
        const uint8_t side = *(const volatile uint8_t *)(uintptr_t)(game + OBJECTS + OBJECT_SIZE * i + 0xa4);
        if (side == 0 || side >= 7) {
            continue;
        }
        for (int b = 0; b < 2; b++) {
            const uint8_t *box = (const uint8_t *)(uintptr_t)(HITBOXES + 20 * i + 10 * b);
            if (!(box[0] & 1)) {
                continue;
            }
            int16_t x1, y1, x2, y2;
            memcpy(&x1, box + 2, 2);
            memcpy(&y1, box + 4, 2);
            memcpy(&x2, box + 6, 2);
            memcpy(&y2, box + 8, 2);
            // As the patched weapon check sizes it: whole tiles across, and down with 8 pixels more
            const int wide = abs(x2 - x1) / 16 + 1, high = (y2 - y1 + 8) / 16 + 1;
            static uint8_t told[8];
            if (!told[side]) {
                told[side] = 1;
                fprintf(stderr, "dos-ice: attacks of side %u break ice blocks\n", side);
            }
            ((BreakBlocks)(uintptr_t)BREAK_BLOCKS)(x1, y1, wide, high, 0, 0, 0);
        }
    }
}
