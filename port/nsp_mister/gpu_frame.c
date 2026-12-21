// dos-mister: whole DS frames drawn by the GPU, in place of the host's software 2D and 3D engines (M6).
//
// The host still runs the LCD line by line, for its interrupts and DMA. frame_state.c keeps the 2D registers of each
// line; after the last one, both screens are drawn here from those registers and from the memory as it is then: the
// 2D engines by port/gl2d, the 3D engine's polygons at BG0's place by port/gl3d.
//
// A screen that uses something the GPU path doesn't draw (g2gl_unsupported, display capture, too many register
// changes down the screen) is drawn by the host in software, 3D layer included, and shown as a picture. That is
// decided at the frame's first line; what only shows further down makes the next frames software.
// DOS_GPU_SOFTWARE=A, B or AB keeps those engines in software, for tests.
#include "gpu_frame.h"

#include "frame_state.h"
#include "gpu3d_internal.h"
#include "vram.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

void dos_gl_adopt(void *(*proc)(const char *));
void dos_gl_frame_start(void);
void dos_gl3d_set_composite(int on);
void dos_gl3d_set_view(float x, float y, float kx, float ky, const int box[4]);
void dos_gl3d_draw(const Gpu3dPolygonList *list);

#define IO16(a) (*(volatile uint16_t *)(uintptr_t)(a))
#define IO32(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define MAX_BANDS 8

DosGpuTimes g_dos_gpu_times;
static bool sOpen;
static bool sSoftware[2];
static const char *sLate[2]; // found after the first line of the last frame
static const Gpu3dRenderer *sSoft;
static const char *sForced;

static double Now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + ts.tv_nsec * 1e-9;
}

// ---- The 3D renderer the host sees -----------------------------------------------------------------------------
// The GPU draws the polygons with the 2D layers, in dos_gpu_frame_draw. For a frame where engine A is software, the
// software renderer draws them at the frame's first line (the list stays the same until the next vblank).
static void Render(const Gpu3dPolygonList *list) { (void)list; }
static void Finish(void) {}
static const uint32_t *Line(int y) { return sSoft->line(y); }
static const Gpu3dRenderer sRenderer = {Render, Render, Finish, Line};

const Gpu3dRenderer *dos_gpu_frame_open(void *(*proc)(const char *name)) {
    if (proc != NULL) {
        dos_gl_adopt(proc);
    }
    if (pc_gpu3d_gl_init() == NULL || !g2gl_init() || (sSoft = pc_gpu3d_software_init()) == NULL) {
        return NULL;
    }
    dos_gl3d_set_composite(1);
    sForced = getenv("DOS_GPU_SOFTWARE");
    sOpen = true;
    return &sRenderer;
}

bool dos_gpu_frame_has(int engine) { return sOpen && !sSoftware[engine]; }

// ---- An engine's registers and memory --------------------------------------------------------------------------
static uint8_t sBgExt[2][0x8000], sObjExt[2][0x2000];

// The extended palettes, out of the CPU's sight in the banks that VRAMCNT gives them. In place when one bank has all
// four slots, else put together
static const uint8_t *BgExt(int engine) {
    const PcVramBank whole = engine == 0 ? PC_VRAM_E : PC_VRAM_H;
    if ((pc_vram_bank_cnt(whole) & 0x87) == (engine == 0 ? 0x84 : 0x82)) {
        return pc_vram_bank(whole);
    }
    memset(sBgExt[engine], 0, sizeof sBgExt[engine]);
    for (PcVramBank bank = PC_VRAM_F; engine == 0 && bank <= PC_VRAM_G; bank++) {
        const uint8_t cnt = pc_vram_bank_cnt(bank);
        if ((cnt & 0x87) == 0x84) {
            memcpy(sBgExt[0] + ((cnt >> 3) & 1) * 0x4000, pc_vram_bank(bank), 0x4000);
        }
    }
    return sBgExt[engine];
}

static const uint8_t *ObjExt(int engine) {
    for (PcVramBank bank = PC_VRAM_F; engine == 0 && bank <= PC_VRAM_G; bank++) {
        if ((pc_vram_bank_cnt(bank) & 0x87) == 0x85) {
            return pc_vram_bank(bank);
        }
    }
    if (engine == 1 && (pc_vram_bank_cnt(PC_VRAM_I) & 0x87) == 0x83) {
        return pc_vram_bank(PC_VRAM_I);
    }
    return sObjExt[engine];
}

static void StateOf(int engine, const DosFrameBand *band, G2glEngine *e) {
    const uint32_t *r = band->regs[engine];
    const uintptr_t at = engine == 0 ? 0 : 1;
    memset(e, 0, sizeof *e);
    e->bg = (const uint8_t *)(0x06000000 + at * 0x200000);
    e->bgSize = engine == 0 ? 0x80000 : 0x20000;
    e->obj = (const uint8_t *)(0x06400000 + at * 0x200000);
    e->objSize = engine == 0 ? 0x40000 : 0x20000;
    e->pal = (const uint8_t *)(0x05000000 + at * 0x400);
    e->oam = (const uint8_t *)(0x07000000 + at * 0x400);
    e->dispcnt = r[0];
    e->bgExt = (r[0] & (1u << 30)) ? BgExt(engine) : sBgExt[engine];
    e->objExt = (r[0] & (1u << 31)) ? ObjExt(engine) : sObjExt[engine];
    for (int bg = 0; bg < 4; bg++) {
        e->bgcnt[bg] = (uint16_t)(r[2 + bg / 2] >> (16 * (bg & 1)));
        e->bgx[bg] = (uint16_t)r[4 + bg];
        e->bgy[bg] = (uint16_t)(r[4 + bg] >> 16);
    }
    for (int w = 0; w < 2; w++) {
        e->winh[w] = (uint16_t)(r[0x40 / 4] >> (16 * w));
        e->winv[w] = (uint16_t)(r[0x44 / 4] >> (16 * w));
    }
    e->winin = (uint16_t)r[0x48 / 4];
    e->winout = (uint16_t)(r[0x48 / 4] >> 16);
    e->mosaic = (uint16_t)r[0x4c / 4];
    e->bldcnt = (uint16_t)r[0x50 / 4];
    e->bldalpha = (uint16_t)(r[0x50 / 4] >> 16);
    e->evy = (uint8_t)(r[0x54 / 4] & 31);
    e->masterBright = band->bright[engine];
}

static bool EngineOn(int engine) {
    return (g_dos_frame.powcnt & 1) && (g_dos_frame.powcnt & (engine == 0 ? 2 : 0x200));
}

// ---- A frame ---------------------------------------------------------------------------------------------------
void dos_gpu_frame_plan(void) {
    if (!sOpen) {
        return;
    }
    const double t0 = Now();
    pc_vram_sync();
    DosFrameBand first;
    dos_frame_read_band(&first, 0);
    for (int engine = 0; engine < 2; engine++) {
        const char *why = NULL;
        if (EngineOn(engine)) {
            G2glEngine e;
            StateOf(engine, &first, &e);
            why = g2gl_unsupported(engine, &e);
            if (why == NULL) {
                why = sLate[engine];
            }
            if (sForced != NULL && strchr(sForced, "AB"[engine]) != NULL) {
                why = "asked for";
            }
            if (engine == 0 && (IO32(0x04000064) >> 31)) {
                why = "display capture";
            }
        }
        sLate[engine] = NULL;
        sSoftware[engine] = why != NULL || dos_frame_recorded();
        if (why != NULL) {
            if (g_dos_gpu_times.reason[engine] != why) {
                fprintf(stderr, "[gpu] frame %u: engine %c in software: %s\n", g_dos_frame.number, "AB"[engine], why);
                g_dos_gpu_times.reason[engine] = why;
            }
            g_dos_gpu_times.software[engine]++;
        }
    }
    if (sSoftware[0]) {
        sSoft->render(pc_gpu3d_rendered);
        sSoft->finish();
    }
    g_dos_gpu_times.plan += Now() - t0;
}

static double s3d;

static void Draw3d(void *ctx, const G2glRect *rect, const int box[4], int shift) {
    (void)ctx;
    const double t0 = Now();
    const float kx = rect->w / 256.0f, ky = rect->h / 192.0f;
    dos_gl3d_set_view(rect->x - (float)shift * kx, rect->y, kx, ky, box);
    dos_gl3d_draw(pc_gpu3d_rendered);
    s3d += Now() - t0;
}

static void DrawEngine(int engine, const G2glRect *rect) {
    const DosFrame *f = &g_dos_frame;
    const uint32_t d = f->band[0].regs[engine][0];
    if (engine == 0 && ((d >> 16) & 3) == 2) {
        // The VRAM display: a bank's own picture (the game's film)
        const uint16_t *bank = (const uint16_t *)(const void *)pc_vram_bank((PcVramBank)((d >> 18) & 3));
        g2gl_draw_bitmap(engine, bank, f->band[0].bright[0], rect);
        return;
    }
    // Bands that differ only in the other engine's registers are drawn as one
    G2glEngine e;
    int from = 0;
    for (int b = 0, drawn = 0; b < f->bands; b++) {
        const DosFrameBand *band = &f->band[b], *next = band + 1;
        const bool last = b + 1 == f->bands;
        if (!last && memcmp(band->regs[engine], next->regs[engine], sizeof band->regs[engine]) == 0 &&
            band->bright[engine] == next->bright[engine]) {
            continue;
        }
        StateOf(engine, band, &e);
        if (b > 0 && sLate[engine] == NULL) {
            sLate[engine] = g2gl_unsupported(engine, &e);
        }
        if (++drawn > MAX_BANDS && !last) {
            sLate[engine] = "registers changed down the screen";
            continue;
        }
        const int to = last ? 192 : next->line;
        g2gl_draw(engine, &e, rect, from, to, Draw3d, NULL);
        from = to;
    }
}

void dos_gpu_frame_draw(const DosPlace *places, int count, const uint32_t *software) {
    const double t0 = Now();
    s3d = 0;
    pc_vram_sync();
    dos_gl_frame_start();
    const int screenA = (g_dos_frame.powcnt & 0x8000) ? 0 : 1;
    for (int i = 0; i < count; i++) {
        const int screen = places[i].screen, engine = screen == screenA ? 0 : 1;
        if (sSoftware[engine]) {
            g2gl_draw_picture(engine, software + screen * 256 * 192, &places[i].rect);
        } else if (!EngineOn(engine)) {
            g2gl_draw_blank(0.0f, &places[i].rect);
        } else {
            DrawEngine(engine, &places[i].rect);
        }
    }
    g_dos_gpu_times.frames++;
    g_dos_gpu_times.draw3d += s3d;
    g_dos_gpu_times.draw2d += Now() - t0 - s3d;
}
