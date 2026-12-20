// dos-mister: the DS's two 2D engines drawn by a fixed-function OpenGL 1.x GPU (Pinedra on the MiSTer).
// See gpu2d_gl.c. It shares the GL context and loader of the 3D renderer (port/gl3d/gpu3d_gl.c).
#pragma once
#include <stdint.h>

// One engine's state for a frame, as the engine would see it at its first line. The memory is read in place.
typedef struct G2glEngine {
    const uint8_t *bg;     // BG VRAM as the engine addresses it (A: 512 KiB, B: 128 KiB)
    uint32_t bgSize;
    const uint8_t *obj;    // OBJ VRAM (A: 256 KiB, B: 128 KiB)
    uint32_t objSize;
    const uint8_t *bgExt;  // 32 KiB: BG extended palette slots 0-3
    const uint8_t *objExt; // 8 KiB: OBJ extended palette
    const uint8_t *pal;    // 1 KiB: BG palette, then OBJ palette
    const uint8_t *oam;    // 1 KiB
    uint32_t dispcnt;
    uint16_t bgcnt[4], bgx[4], bgy[4];
    uint16_t bldcnt, bldalpha, masterBright;
    uint8_t evy;
} G2glEngine;

// Memory regions for g2gl_dirty
enum { G2GL_BG, G2GL_OBJ, G2GL_BGEXT, G2GL_OBJEXT, G2GL_PAL, G2GL_OAM };

typedef struct G2glStats {
    unsigned long long frames, layerDecodes, spriteDecodes, sprites, draws, unsupported;
    double decodeSeconds; // decoding and uploading layers and sprites
} G2glStats;
extern G2glStats g_g2gl_stats;

// After the GL context is open (pc_gpu3d_gl_init). Returns 0 when the GL calls it needs are missing.
int g2gl_init(void);
// Bytes [offset, offset + size) of a region of an engine changed since its last draw.
void g2gl_dirty(int engine, int region, uint32_t offset, uint32_t size);
// Draws an engine's screen at (x, y) in window pixels from the top left, scale times the DS's size. draw3d, when
// given, is called at the 3D layer's place (BG0 with DISPCNT's 3D bit) and draws it into the same framebuffer.
void g2gl_draw(int engine, const G2glEngine *e, int x, int y, int scale, void (*draw3d)(void *), void *ctx);
// Re-decode every layer on each draw (the worst case, as in a room that streams its maps every frame)
void g2gl_set_always_decode(int on);
