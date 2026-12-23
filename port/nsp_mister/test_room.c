// dos-mister: a test mode that starts the game in a chosen room, for runs that cover the whole castle without playing
// to each place (docs/native-port-plan.md, R4). DOS_TEST_ROOM=<sector>:<room>[:<x>:<y>[:<save slot>[:<game mode>]]],
// in decimal: the position in pixels (default 128, 96), the slot of the run's save file to load first (default 0), and
// the game mode byte the run starts with (default 0, Soma's game; DSVEdit sets it to 0, as a save can hold another).
//
// It does what DSVEdit's room test does (LagoLunatic/DSVEdit, asm/dos_room_test.asm, MIT): the title screen's state at
// 0x0203E514 becomes a function that loads the save, puts the player in the room and returns 0, which has the state
// manager load the game from there. The addresses are DSVEdit's, for Dawn of Sorrow (USA).
//
// Once the room is there, the log says how many rooms its sector has (the castle's sector list, which DSVEdit reads
// through the word at 0x02006FC4), for a script to go through them all.
//
// DOS_UNLOCK_ALL=1, with or without a room, puts Boss Rush, Sound Mode and Julius Mode on the title menu as if the game
// had been finished: the three checks of the system save's unlock bits (0x0203E3B0, 0x0203E3E0, 0x0203E410, where
// DSVEdit's dos_unlock_everything.asm patches) read all three bits set.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define TITLE_STATE 0x0203e514u
#define SET_TOP_SCREEN 0x0203be9cu
#define LOAD_SAVE 0x02010bc4u
#define UNKNOWN_FLAG 0x020f6df7u // "unknown value we have to set for it to load" (DSVEdit)
#define GAME_MODE 0x020f7256u
#define SECTOR 0x020f7008u
#define ROOM 0x020f7009u
#define X_POS 0x020f7018u
#define Y_POS 0x020f701cu
#define SECTOR_LIST_WORD 0x02006fc4u
#define MOV_R0_7 0xe3a00007u

static const uint32_t kUnlockChecks[] = {0x0203e3b0u, 0x0203e3e0u, 0x0203e410u};

static int sSector = -1, sRoom, sX = 128, sY = 96, sSlot, sMode;
static unsigned sStartedAt;

unsigned int pc_lcd_frame_count(void);

static int TitleState(void) {
    ((void (*)(int))SET_TOP_SCREEN)(4);
    ((void (*)(int))LOAD_SAVE)(sSlot);
    *(volatile uint8_t *)UNKNOWN_FLAG = 0;
    *(volatile uint8_t *)GAME_MODE = (uint8_t)sMode;
    *(volatile uint8_t *)SECTOR = (uint8_t)sSector;
    *(volatile uint8_t *)ROOM = (uint8_t)sRoom;
    *(volatile uint32_t *)X_POS = (uint32_t)sX << 12;
    *(volatile uint32_t *)Y_POS = (uint32_t)sY << 12;
    sStartedAt = pc_lcd_frame_count();
    fprintf(stderr, "dos-test: sector %d room %d from save slot %d, game mode %d, at frame %u\n", sSector, sRoom, sSlot,
            sMode, sStartedAt);
    return 0;
}

static int IsGamePointer(uint32_t p) {
    return p >= 0x02000000u && p < 0x02400000u;
}

// The rooms of the sector given, as the sector list holds them: their pointers until a zero
static int RoomCount(int sector) {
    const uint32_t list = *(const volatile uint32_t *)SECTOR_LIST_WORD;
    if (!IsGamePointer(list)) {
        return -1;
    }
    const uint32_t rooms = ((const volatile uint32_t *)list)[sector];
    if (!IsGamePointer(rooms)) {
        return -1;
    }
    int count = 0;
    while (count < 255 && IsGamePointer(((const volatile uint32_t *)rooms)[count])) {
        count++;
    }
    return count;
}

// Each frame, on the game's thread
void dos_test_room_frame(void) {
    static int state; // 0 not looked at, 1 installed, 2 room count said, 3 off
    if (state == 0) {
        const char *unlock = getenv("DOS_UNLOCK_ALL");
        if (unlock != NULL && unlock[0] == '1') {
            for (unsigned i = 0; i < sizeof kUnlockChecks / sizeof kUnlockChecks[0]; i++) {
                *(volatile uint32_t *)kUnlockChecks[i] = MOV_R0_7;
                __builtin___clear_cache((char *)kUnlockChecks[i], (char *)kUnlockChecks[i] + 4);
            }
            fprintf(stderr, "dos-test: Boss Rush, Sound Mode and Julius Mode unlocked\n");
        }
        const char *spec = getenv("DOS_TEST_ROOM");
        if (spec == NULL || sscanf(spec, "%d:%d:%d:%d:%d:%d", &sSector, &sRoom, &sX, &sY, &sSlot, &sMode) < 2) {
            state = 3;
            return;
        }
        // LDR PC, [PC, #-4] and the function's address: the state becomes a call to TitleState
        volatile uint32_t *code = (volatile uint32_t *)TITLE_STATE;
        code[0] = 0xe51ff004u;
        code[1] = (uint32_t)(uintptr_t)TitleState;
        __builtin___clear_cache((char *)TITLE_STATE, (char *)TITLE_STATE + 8);
        state = 1;
        return;
    }
    // The room's overlay is in by then
    if (state == 1 && sStartedAt != 0 && pc_lcd_frame_count() > sStartedAt + 120) {
        fprintf(stderr, "dos-test: sector %d has %d rooms\n", sSector, RoomCount(sSector));
        state = 2;
    }
}
