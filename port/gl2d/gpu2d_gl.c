// dos-mister: the DS's two 2D engines drawn by a fixed-function OpenGL 1.x GPU (Pinedra on the MiSTer).
//
// The DS's 2D engines compose each scanline from up to four BG layers and 128 OBJs in VRAM. A CPU model of that
// redraws every pixel of both screens every frame, ~25 ms a frame on the MiSTer's A9. Here the GPU draws them:
// - each text BG layer is decoded from VRAM to an RGBA texture of the layer's size, and decoded again only when its
//   map, characters, palette or registers change; scrolling is the texture's offset (wrapping)
// - each OBJ is decoded once into an atlas of sprites, kept while its characters and palette stay the same, and
//   drawn as a quad (flips by texture coordinates, affine OBJs by transforming the quad's corners)
// - the layers go back to front by the DS's priorities (BGs of a priority under its OBJs, lower OAM index on top),
//   with the 3D layer drawn at BG0's place into the same framebuffer by port/gl3d/gpu3d_gl.c (composite mode)
// - colour 0 is transparent (alpha test); the backdrop is palette colour 0
// - alpha blending (BLDCNT effect 1) for semi-transparent OBJs and first-target layers: EVA as the source's
//   alpha, the destination kept whole when EVB is 16 or more, else weighted by 1 - EVA (exact when EVA + EVB = 16)
// - master brightness as a white or black quad over the screen
// What it leaves out for now (counted in g_g2gl_stats.unsupported, the layer or OBJ is not drawn): affine and
// extended (bitmap) BGs, bitmap and window OBJs, windows, mosaic, brighten/darken effects (BLDCNT 2 and 3), the
// second-target rule (a blend happens over whatever is below), display modes 2 and 3, mid-frame register changes.
// None of these show in the room scene measured (tools/g2replay/g2stats.py).
#include "gpu2d_gl.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

void *dos_gl_proc(const char *name);
void dos_gl_window_size(int *w, int *h);

enum {
    K_ZERO = 0,
    K_ONE = 1,
    K_TRIANGLES = 0x0004,
    K_GREATER = 0x0204,
    K_SRC_ALPHA = 0x0302,
    K_ONE_MINUS_SRC_ALPHA = 0x0303,
    K_CULL_FACE = 0x0B44,
    K_DEPTH_TEST = 0x0B71,
    K_ALPHA_TEST = 0x0BC0,
    K_BLEND = 0x0BE2,
    K_SCISSOR_TEST = 0x0C11,
    K_TEXTURE_2D = 0x0DE1,
    K_UNSIGNED_BYTE = 0x1401,
    K_UNSIGNED_SHORT = 0x1403,
    K_FLOAT = 0x1406,
    K_RGBA = 0x1908,
    K_MODULATE = 0x2100,
    K_TEXTURE_ENV_MODE = 0x2200,
    K_TEXTURE_ENV = 0x2300,
    K_NEAREST = 0x2600,
    K_TEXTURE_MAG_FILTER = 0x2800,
    K_TEXTURE_MIN_FILTER = 0x2801,
    K_TEXTURE_WRAP_S = 0x2802,
    K_TEXTURE_WRAP_T = 0x2803,
    K_REPEAT = 0x2901,
    K_COLOR_BUFFER_BIT = 0x4000,
    K_CLAMP_TO_EDGE = 0x812F,
};

#define G2_FUNCS(X)                                                                                                   \
    X(void, Enable, (unsigned))                                                                                       \
    X(void, Disable, (unsigned))                                                                                      \
    X(void, BlendFunc, (unsigned, unsigned))                                                                          \
    X(void, AlphaFunc, (unsigned, float))                                                                             \
    X(void, BindTexture, (unsigned, unsigned))                                                                        \
    X(void, GenTextures, (int, unsigned *))                                                                           \
    X(void, TexParameteri, (unsigned, unsigned, int))                                                                 \
    X(void, TexImage2D, (unsigned, int, int, int, int, int, unsigned, unsigned, const void *))                        \
    X(void, TexSubImage2D, (unsigned, int, int, int, int, int, unsigned, unsigned, const void *))                     \
    X(void, TexEnvi, (unsigned, unsigned, int))                                                                       \
    X(void, VertexPointer, (int, unsigned, int, const void *))                                                        \
    X(void, TexCoordPointer, (int, unsigned, int, const void *))                                                      \
    X(void, ColorPointer, (int, unsigned, int, const void *))                                                         \
    X(void, DrawElements, (unsigned, int, unsigned, const void *))                                                    \
    X(void, Scissor, (int, int, int, int))                                                                            \
    X(void, Clear, (unsigned))                                                                                        \
    X(void, ClearColor, (float, float, float, float))
#define G2_DECLARE(ret, name, args) static ret(*gl_##name) args;
G2_FUNCS(G2_DECLARE)

G2glStats g_g2gl_stats;
static int sWindowW, sWindowH;
static bool sAlwaysDecode;

static double Now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + ts.tv_nsec * 1e-9;
}

static inline uint16_t Read16(const uint8_t *base, uint32_t mask, uint32_t a) {
    return (uint16_t)(base[a & mask] | base[(a + 1) & mask] << 8);
}

static inline uint32_t Rgba(uint16_t c) {
    uint32_t r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
    return (r << 3 | r >> 2) | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2) << 16 | 0xFFu << 24;
}

// ---- What changed since an engine's last draw ------------------------------------------------------------------
static const uint8_t kShift[6] = {10, 10, 10, 10, 9, 10};
static uint32_t sDirty[2][6][16];
static bool sAnyDirty[2][6];

void g2gl_dirty(int engine, int region, uint32_t offset, uint32_t size) {
    if (size == 0) {
        return;
    }
    uint32_t first = offset >> kShift[region], last = (offset + size - 1) >> kShift[region];
    for (uint32_t c = first; c <= last && c < 512; c++) {
        sDirty[engine][region][c >> 5] |= 1u << (c & 31);
    }
    sAnyDirty[engine][region] = true;
}

static bool RangeDirty(int engine, int region, uint32_t start, uint32_t end) {
    if (!sAnyDirty[engine][region] || end <= start) {
        return false;
    }
    uint32_t first = start >> kShift[region], last = (end - 1) >> kShift[region];
    for (uint32_t c = first; c <= last && c < 512; c++) {
        if (sDirty[engine][region][c >> 5] & (1u << (c & 31))) {
            return true;
        }
    }
    return false;
}

// ---- Quads -----------------------------------------------------------------------------------------------------
typedef struct G2Vertex {
    float x, y, z, w;
    float s, t;
    uint8_t r, g, b, a;
} G2Vertex;

#define MAX_QUADS 2048
static G2Vertex sV[MAX_QUADS * 4];
static uint16_t sI[MAX_QUADS * 6];
static int sQuads;
static unsigned sBound; // texture bound, 0 none
static int sBlend;      // 0 off, 1 alpha with the destination kept, 2 alpha with 1 - source
static bool sTextured;

static void Flush(void) {
    if (sQuads > 0) {
        gl_DrawElements(K_TRIANGLES, sQuads * 6, K_UNSIGNED_SHORT, sI);
        g_g2gl_stats.draws++;
    }
    sQuads = 0;
}

static void UseTexture(unsigned tex) {
    if (tex != sBound) {
        Flush();
        gl_BindTexture(K_TEXTURE_2D, tex);
        sBound = tex;
    }
    if (!sTextured) {
        Flush();
        gl_Enable(K_TEXTURE_2D);
        sTextured = true;
    }
}

static void UseBlend(int blend) {
    if (blend == sBlend) {
        return;
    }
    Flush();
    if (blend == 0) {
        gl_Disable(K_BLEND);
    } else {
        if (sBlend == 0) {
            gl_Enable(K_BLEND);
        }
        gl_BlendFunc(K_SRC_ALPHA, blend == 1 ? K_ONE : K_ONE_MINUS_SRC_ALPHA);
    }
    sBlend = blend;
}

// Corners in order top left, top right, bottom right, bottom left; texture coordinates likewise
static void Quad(const float *xy, const float *st, uint8_t gray, uint8_t alpha) {
    if (sQuads == MAX_QUADS) {
        Flush();
    }
    G2Vertex *v = &sV[sQuads * 4];
    for (int k = 0; k < 4; k++) {
        v[k] = (G2Vertex){xy[k * 2], xy[k * 2 + 1], 0.0f, 1.0f, st[k * 2], st[k * 2 + 1], gray, gray, gray, alpha};
    }
    sQuads++;
}

static void Rect(float x0, float y0, float x1, float y1, float s0, float t0, float s1, float t1, uint8_t alpha) {
    const float xy[8] = {x0, y0, x1, y0, x1, y1, x0, y1};
    const float st[8] = {s0, t0, s1, t0, s1, t1, s0, t1};
    Quad(xy, st, 255, alpha);
}

// The 2D state, again after the 3D layer drew with its own
static void Begin2d(int sx, int sy, int scale) {
    gl_Disable(K_DEPTH_TEST);
    gl_Disable(K_CULL_FACE);
    gl_Enable(K_ALPHA_TEST);
    gl_AlphaFunc(K_GREATER, 0.0f);
    gl_Enable(K_TEXTURE_2D);
    gl_TexEnvi(K_TEXTURE_ENV, K_TEXTURE_ENV_MODE, K_MODULATE);
    gl_Disable(K_BLEND);
    gl_Enable(K_SCISSOR_TEST);
    gl_Scissor(sx, sWindowH - sy - 192 * scale, 256 * scale, 192 * scale);
    gl_VertexPointer(4, K_FLOAT, sizeof(G2Vertex), &sV[0].x);
    gl_TexCoordPointer(2, K_FLOAT, sizeof(G2Vertex), &sV[0].s);
    gl_ColorPointer(4, K_UNSIGNED_BYTE, sizeof(G2Vertex), &sV[0].r);
    sBound = 0;
    sBlend = 0;
    sTextured = true;
}

// ---- BG layers -------------------------------------------------------------------------------------------------
typedef struct Layer {
    unsigned tex;
    int w, h;
    uint32_t key, mapBase, charBase;
    bool valid;
} Layer;
static Layer sLayer[2][4];
static uint32_t sPixels[512 * 512];
static uint32_t sLut[2][512]; // BG then OBJ palette as RGBA, per engine, this frame

static bool IsText(int mode, int bg) {
    return bg < 2 || (bg == 2 && (mode == 0 || mode == 1 || mode == 3)) || (bg == 3 && mode == 0);
}

static void DecodeText(const G2glEngine *e, int engine, int bg, const Layer *l) {
    const uint16_t cnt = e->bgcnt[bg];
    const uint32_t mask = e->bgSize - 1;
    const bool c256 = (cnt & 0x80) != 0;
    const bool ext = c256 && (e->dispcnt & (1u << 30));
    const int slot = bg < 2 && (cnt & 0x2000) ? bg + 2 : bg;
    static uint32_t extLut[16][256];
    bool extReady[16] = {false};
    const int w = l->w, h = l->h;
    for (int ty = 0; ty < h / 8; ty++) {
        for (int tx = 0; tx < w / 8; tx++) {
            uint32_t ma = l->mapBase + (uint32_t)(((tx >> 5) + (ty >> 5) * (w >> 8)) * 0x800) +
                          (uint32_t)(((ty & 31) * 32 + (tx & 31)) * 2);
            uint16_t entry = Read16(e->bg, mask, ma);
            uint32_t tile = entry & 0x3ff;
            bool hf = (entry & 0x400) != 0, vf = (entry & 0x800) != 0;
            uint32_t pal = entry >> 12;
            uint32_t *dst = sPixels + (size_t)ty * 8 * w + tx * 8;
            if (!c256) {
                const uint32_t *p = sLut[engine] + pal * 16;
                uint32_t ta = l->charBase + tile * 32;
                for (int py = 0; py < 8; py++) {
                    uint32_t row = ta + (uint32_t)(vf ? 7 - py : py) * 4;
                    uint32_t *o = dst + py * w;
                    for (int px = 0; px < 8; px++) {
                        uint8_t byte = e->bg[(row + (px >> 1)) & mask];
                        uint32_t idx = (px & 1) ? byte >> 4 : byte & 15;
                        o[hf ? 7 - px : px] = idx ? p[idx] : 0;
                    }
                }
            } else {
                const uint32_t *p = sLut[engine];
                if (ext) {
                    if (!extReady[pal]) {
                        const uint8_t *src = e->bgExt + slot * 0x2000 + pal * 512;
                        for (int i = 0; i < 256; i++) {
                            extLut[pal][i] = Rgba((uint16_t)(src[i * 2] | src[i * 2 + 1] << 8));
                        }
                        extReady[pal] = true;
                    }
                    p = extLut[pal];
                }
                uint32_t ta = l->charBase + tile * 64;
                for (int py = 0; py < 8; py++) {
                    uint32_t row = ta + (uint32_t)(vf ? 7 - py : py) * 8;
                    uint32_t *o = dst + py * w;
                    for (int px = 0; px < 8; px++) {
                        uint32_t idx = e->bg[(row + px) & mask];
                        o[hf ? 7 - px : px] = idx ? p[idx] : 0;
                    }
                }
            }
        }
    }
}

static void PrepareLayer(int engine, const G2glEngine *e, int bg) {
    Layer *l = &sLayer[engine][bg];
    const uint16_t cnt = e->bgcnt[bg];
    const uint32_t d = e->dispcnt;
    static const int kW[4] = {256, 512, 256, 512}, kH[4] = {256, 256, 512, 512};
    uint32_t mapBase = (uint32_t)((cnt >> 8) & 31) * 0x800, charBase = (uint32_t)((cnt >> 2) & 15) * 0x4000;
    if (engine == 0) {
        mapBase += ((d >> 27) & 7) * 0x10000;
        charBase += ((d >> 24) & 7) * 0x10000;
    }
    const int w = kW[cnt >> 14], h = kH[cnt >> 14];
    const bool c256 = (cnt & 0x80) != 0;
    const uint32_t key = (uint32_t)(cnt & 0xffbc) | (d & (1u << 30)) >> 14 | (uint32_t)(d & 7) << 17;
    bool decode = sAlwaysDecode || !l->valid || l->key != key || l->mapBase != mapBase || l->charBase != charBase;
    if (!decode) {
        uint32_t mapSize = (uint32_t)(w / 256) * (uint32_t)(h / 256) * 0x800;
        decode = RangeDirty(engine, G2GL_BG, mapBase, mapBase + mapSize) ||
                 RangeDirty(engine, G2GL_BG, charBase, charBase + 1024u * (c256 ? 64u : 32u)) ||
                 RangeDirty(engine, G2GL_PAL, 0, 0x200) ||
                 (c256 && (d & (1u << 30)) && RangeDirty(engine, G2GL_BGEXT, 0, 0x8000));
    }
    if (!decode) {
        return;
    }
    double t0 = Now();
    Flush();
    l->key = key;
    l->mapBase = mapBase;
    l->charBase = charBase;
    bool resize = !l->valid || l->w != w || l->h != h;
    l->w = w;
    l->h = h;
    DecodeText(e, engine, bg, l);
    if (l->tex == 0) {
        gl_GenTextures(1, &l->tex);
    }
    gl_BindTexture(K_TEXTURE_2D, l->tex);
    sBound = l->tex;
    if (resize) {
        gl_TexParameteri(K_TEXTURE_2D, K_TEXTURE_MIN_FILTER, K_NEAREST);
        gl_TexParameteri(K_TEXTURE_2D, K_TEXTURE_MAG_FILTER, K_NEAREST);
        gl_TexParameteri(K_TEXTURE_2D, K_TEXTURE_WRAP_S, K_REPEAT);
        gl_TexParameteri(K_TEXTURE_2D, K_TEXTURE_WRAP_T, K_REPEAT);
        gl_TexImage2D(K_TEXTURE_2D, 0, K_RGBA, w, h, 0, K_RGBA, K_UNSIGNED_BYTE, sPixels);
    } else {
        gl_TexSubImage2D(K_TEXTURE_2D, 0, 0, 0, w, h, K_RGBA, K_UNSIGNED_BYTE, sPixels);
    }
    l->valid = true;
    g_g2gl_stats.layerDecodes++;
    g_g2gl_stats.decodeSeconds += Now() - t0;
}

static void DrawLayer(int engine, const G2glEngine *e, int bg, int sx, int sy, int scale, uint8_t alpha) {
    const Layer *l = &sLayer[engine][bg];
    UseTexture(l->tex);
    float s0 = (float)(e->bgx[bg] & 511) / (float)l->w, t0 = (float)(e->bgy[bg] & 511) / (float)l->h;
    float s1 = s0 + 256.0f / (float)l->w, t1 = t0 + 192.0f / (float)l->h;
    Rect((float)sx, (float)sy, (float)(sx + 256 * scale), (float)(sy + 192 * scale), s0, t0, s1, t1, alpha);
}

// ---- OBJs ------------------------------------------------------------------------------------------------------
#define PAGE_SIZE 512
#define PAGES 4
#define SPRITE_SLOTS 4096 // hash table, a power of two
typedef struct Sprite {
    uint64_t key; // 0 free
    uint16_t page, x, y, w, h;
    uint32_t start, end; // OBJ VRAM bytes read
} Sprite;
static Sprite sSprites[SPRITE_SLOTS];
static int sSpriteCount;
static unsigned sPageTex[PAGES];
static int sShelfX[PAGES], sShelfY[PAGES], sShelfH[PAGES];

static const uint8_t kObjW[3][4] = {{8, 16, 32, 64}, {16, 32, 32, 64}, {8, 8, 16, 32}};
static const uint8_t kObjH[3][4] = {{8, 16, 32, 64}, {8, 8, 16, 32}, {16, 32, 32, 64}};

static void FlushSprites(void) {
    Flush();
    memset(sSprites, 0, sizeof sSprites);
    sSpriteCount = 0;
    memset(sShelfX, 0, sizeof sShelfX);
    memset(sShelfY, 0, sizeof sShelfY);
    memset(sShelfH, 0, sizeof sShelfH);
}

static bool Allocate(int w, int h, uint16_t *page, uint16_t *x, uint16_t *y) {
    for (int p = 0; p < PAGES; p++) {
        int sx = sShelfX[p], sy = sShelfY[p], sh = sShelfH[p];
        if (sx + w > PAGE_SIZE) {
            sx = 0;
            sy += sh;
            sh = 0;
        }
        if (sy + h > PAGE_SIZE) {
            continue;
        }
        *page = (uint16_t)p;
        *x = (uint16_t)sx;
        *y = (uint16_t)sy;
        sShelfX[p] = sx + w;
        sShelfY[p] = sy;
        sShelfH[p] = h > sh ? h : sh;
        return true;
    }
    return false;
}

// The sprites of an engine whose characters or palette changed are forgotten (their atlas space stays used until
// the atlas fills and starts again)
static void InvalidateSprites(int engine) {
    bool pal = RangeDirty(engine, G2GL_PAL, 0x200, 0x400) || sAnyDirty[engine][G2GL_OBJEXT];
    if (!pal && !sAnyDirty[engine][G2GL_OBJ]) {
        return;
    }
    for (int i = 0; i < SPRITE_SLOTS; i++) {
        Sprite *s = &sSprites[i];
        if (s->key != 0 && (int)(s->key & 1) == engine && (pal || RangeDirty(engine, G2GL_OBJ, s->start, s->end))) {
            s->key = 1ull << 63; // a tombstone keeps the probe chains intact
        }
    }
}

static const Sprite *SpriteFor(int engine, const G2glEngine *e, uint16_t a0, uint16_t a1, uint16_t a2) {
    const int shape = (a0 >> 14) & 3, size = (a1 >> 14) & 3;
    const int w = kObjW[shape][size], h = kObjH[shape][size];
    const bool c256 = (a0 & 0x2000) != 0;
    const bool ext = c256 && (e->dispcnt & (1u << 31));
    const uint32_t tile = a2 & 0x3ff, pal = a2 >> 12;
    const uint32_t mapping = (e->dispcnt >> 4) & 1, boundary = (e->dispcnt >> 20) & 3;
    const uint64_t key = (uint64_t)engine | (uint64_t)tile << 1 | (uint64_t)shape << 11 | (uint64_t)size << 13 |
                         (uint64_t)c256 << 15 | (uint64_t)(c256 && !ext ? 0 : pal) << 16 | (uint64_t)ext << 20 |
                         (uint64_t)mapping << 21 | (uint64_t)boundary << 22 | 1ull << 24;
    uint32_t hash = (uint32_t)((key * 0x9E3779B97F4A7C15ull) >> 40) & (SPRITE_SLOTS - 1);
    int tomb = -1;
    for (int probe = 0; probe < SPRITE_SLOTS; probe++) {
        Sprite *s = &sSprites[(hash + (uint32_t)probe) & (SPRITE_SLOTS - 1)];
        if (s->key == key) {
            return s;
        }
        if (s->key == 1ull << 63) {
            if (tomb < 0) {
                tomb = (int)((hash + (uint32_t)probe) & (SPRITE_SLOTS - 1));
            }
            continue;
        }
        if (s->key == 0) {
            if (tomb < 0) {
                tomb = (int)((hash + (uint32_t)probe) & (SPRITE_SLOTS - 1));
            }
            break;
        }
    }
    double t0 = Now();
    uint16_t page, x, y;
    if (tomb < 0 || sSpriteCount >= SPRITE_SLOTS / 2 || !Allocate(w, h, &page, &x, &y)) {
        FlushSprites();
        if (!Allocate(w, h, &page, &x, &y)) {
            return NULL;
        }
        tomb = (int)hash;
    }
    Sprite *s = &sSprites[tomb];
    // Decode
    const uint32_t mask = e->objSize - 1;
    const uint32_t tileBytes = c256 ? 64 : 32;
    uint32_t base, rowStride, colStride;
    if (mapping) {
        base = tile * (32u << boundary);
        colStride = tileBytes;
        rowStride = (uint32_t)(w / 8) * tileBytes;
    } else {
        base = tile * 32;
        colStride = tileBytes;
        rowStride = 32 * 32;
    }
    static uint32_t extLut[256];
    const uint32_t *p = sLut[engine] + 256 + (c256 ? 0 : pal * 16);
    if (ext) {
        const uint8_t *src = e->objExt + pal * 512;
        for (int i = 0; i < 256; i++) {
            extLut[i] = Rgba((uint16_t)(src[i * 2] | src[i * 2 + 1] << 8));
        }
        p = extLut;
    }
    for (int ty = 0; ty < h / 8; ty++) {
        for (int tx = 0; tx < w / 8; tx++) {
            uint32_t ta = base + (uint32_t)ty * rowStride + (uint32_t)tx * colStride;
            for (int py = 0; py < 8; py++) {
                uint32_t *o = sPixels + (size_t)(ty * 8 + py) * w + tx * 8;
                if (c256) {
                    for (int px = 0; px < 8; px++) {
                        uint32_t idx = e->obj[(ta + (uint32_t)py * 8 + (uint32_t)px) & mask];
                        o[px] = idx ? p[idx] : 0;
                    }
                } else {
                    for (int px = 0; px < 8; px++) {
                        uint8_t byte = e->obj[(ta + (uint32_t)py * 4 + (uint32_t)(px >> 1)) & mask];
                        uint32_t idx = (px & 1) ? byte >> 4 : byte & 15;
                        o[px] = idx ? p[idx] : 0;
                    }
                }
            }
        }
    }
    Flush(); // quads already batched may sample this page
    gl_BindTexture(K_TEXTURE_2D, sPageTex[page]);
    sBound = sPageTex[page];
    gl_TexSubImage2D(K_TEXTURE_2D, 0, x, y, w, h, K_RGBA, K_UNSIGNED_BYTE, sPixels);
    *s = (Sprite){key, page, x, y, (uint16_t)w, (uint16_t)h, base,
                  base + (uint32_t)(h / 8 - 1) * rowStride + (uint32_t)(w / 8) * colStride};
    sSpriteCount++;
    g_g2gl_stats.spriteDecodes++;
    g_g2gl_stats.decodeSeconds += Now() - t0;
    return s;
}

typedef struct ObjList {
    uint8_t index[128];
    int count;
} ObjList;

static void DrawSprites(int engine, const G2glEngine *e, const ObjList *list, int sx, int sy, int scale) {
    const uint8_t *oam = e->oam;
    const int effect = (e->bldcnt >> 6) & 3;
    const int eva = (e->bldalpha & 31) > 16 ? 16 : (e->bldalpha & 31);
    const int evb = ((e->bldalpha >> 8) & 31) > 16 ? 16 : ((e->bldalpha >> 8) & 31);
    const bool objFirst = effect == 1 && (e->bldcnt & 0x10);
    const float k = (float)scale;
    for (int n = list->count - 1; n >= 0; n--) {
        const int i = list->index[n];
        uint16_t a0 = (uint16_t)(oam[i * 8] | oam[i * 8 + 1] << 8);
        uint16_t a1 = (uint16_t)(oam[i * 8 + 2] | oam[i * 8 + 3] << 8);
        uint16_t a2 = (uint16_t)(oam[i * 8 + 4] | oam[i * 8 + 5] << 8);
        const Sprite *s = SpriteFor(engine, e, a0, a1, a2);
        if (s == NULL) {
            continue;
        }
        const bool semi = ((a0 >> 10) & 3) == 1;
        if (semi || objFirst) {
            UseBlend(evb >= 16 ? 1 : 2);
        } else {
            UseBlend(0);
        }
        uint8_t alpha = (semi || objFirst) ? (uint8_t)(eva * 255 / 16) : 255;
        if (alpha == 0) {
            continue;
        }
        UseTexture(sPageTex[s->page]);
        const float w = s->w, h = s->h;
        const float inv = 1.0f / PAGE_SIZE;
        float s0 = s->x * inv, t0 = s->y * inv, s1 = (s->x + w) * inv, t1 = (s->y + h) * inv;
        int x = a1 & 0x1ff;
        if (x >= 256) {
            x -= 512;
        }
        int y = a0 & 0xff;
        const bool affine = (a0 & 0x100) != 0;
        const bool twice = affine && (a0 & 0x200);
        const int bh = twice ? s->h * 2 : s->h;
        if (y + bh > 256) {
            y -= 256;
        }
        if (!affine) {
            if (a1 & 0x1000) {
                float tmp = s0;
                s0 = s1;
                s1 = tmp;
            }
            if (a1 & 0x2000) {
                float tmp = t0;
                t0 = t1;
                t1 = tmp;
            }
            Rect(sx + x * k, sy + y * k, sx + (x + w) * k, sy + (y + h) * k, s0, t0, s1, t1, alpha);
            continue;
        }
        // Texture = A (screen - centre) + texture centre, A in 8.8: the sprite's corners go to the screen by A's
        // inverse
        const int group = (a1 >> 9) & 31;
        const int16_t pa = (int16_t)(oam[group * 32 + 6] | oam[group * 32 + 7] << 8);
        const int16_t pb = (int16_t)(oam[group * 32 + 14] | oam[group * 32 + 15] << 8);
        const int16_t pc = (int16_t)(oam[group * 32 + 22] | oam[group * 32 + 23] << 8);
        const int16_t pd = (int16_t)(oam[group * 32 + 30] | oam[group * 32 + 31] << 8);
        const float det = (float)pa * pd - (float)pb * pc;
        if (det == 0.0f) {
            continue;
        }
        const float ia = 256.0f * pd / det, ib = -256.0f * pb / det, ic = -256.0f * pc / det, id = 256.0f * pa / det;
        const float cx = x + (twice ? w : w / 2), cy = y + (twice ? h : h / 2);
        const float tx[4] = {-w / 2, w / 2, w / 2, -w / 2}, ty[4] = {-h / 2, -h / 2, h / 2, h / 2};
        float xy[8];
        for (int c = 0; c < 4; c++) {
            xy[c * 2] = sx + (cx + ia * tx[c] + ib * ty[c]) * k;
            xy[c * 2 + 1] = sy + (cy + ic * tx[c] + id * ty[c]) * k;
        }
        const float st[8] = {s0, t0, s1, t0, s1, t1, s0, t1};
        Quad(xy, st, 255, alpha);
    }
    UseBlend(0);
}

// ---- A screen --------------------------------------------------------------------------------------------------
int g2gl_init(void) {
#define G2_LOAD(ret, name, args)                                                                                      \
    if ((*(void **)&gl_##name = dos_gl_proc("gl" #name)) == NULL) {                                                   \
        fprintf(stderr, "[gl2d] no gl" #name "\n");                                                                   \
        return 0;                                                                                                     \
    }
    G2_FUNCS(G2_LOAD)
    dos_gl_window_size(&sWindowW, &sWindowH);
    for (int q = 0; q < MAX_QUADS; q++) {
        static const uint16_t kOrder[6] = {0, 1, 2, 0, 2, 3};
        for (int k = 0; k < 6; k++) {
            sI[q * 6 + k] = (uint16_t)(q * 4 + kOrder[k]);
        }
    }
    gl_GenTextures(PAGES, sPageTex);
    for (int p = 0; p < PAGES; p++) {
        gl_BindTexture(K_TEXTURE_2D, sPageTex[p]);
        gl_TexParameteri(K_TEXTURE_2D, K_TEXTURE_MIN_FILTER, K_NEAREST);
        gl_TexParameteri(K_TEXTURE_2D, K_TEXTURE_MAG_FILTER, K_NEAREST);
        gl_TexParameteri(K_TEXTURE_2D, K_TEXTURE_WRAP_S, K_CLAMP_TO_EDGE);
        gl_TexParameteri(K_TEXTURE_2D, K_TEXTURE_WRAP_T, K_CLAMP_TO_EDGE);
        gl_TexImage2D(K_TEXTURE_2D, 0, K_RGBA, PAGE_SIZE, PAGE_SIZE, 0, K_RGBA, K_UNSIGNED_BYTE, NULL);
    }
    const char *always = getenv("DOS_G2_ALWAYS_DECODE");
    sAlwaysDecode = always && *always == '1';
    return 1;
}

void g2gl_set_always_decode(int on) { sAlwaysDecode = on != 0; }

void g2gl_draw(int engine, const G2glEngine *e, int sx, int sy, int scale, void (*draw3d)(void *), void *ctx) {
    const uint32_t d = e->dispcnt;
    const int mode = d & 7;
    const int display = (d >> 16) & 3;
    g_g2gl_stats.frames++;
    Begin2d(sx, sy, scale);
    if (display == 0 || (d & 0x80)) {
        // Screen off or forced blank: white
        gl_ClearColor(1.0f, 1.0f, 1.0f, 1.0f);
        gl_Clear(K_COLOR_BUFFER_BIT);
        goto done;
    }
    if (display != 1) {
        g_g2gl_stats.unsupported++;
        goto done;
    }
    if (d & 0xE000) { // windows
        g_g2gl_stats.unsupported++;
    }
    for (int i = 0; i < 512; i++) {
        sLut[engine][i] = Rgba((uint16_t)(e->pal[i * 2] | e->pal[i * 2 + 1] << 8));
    }
    {
        uint32_t back = sLut[engine][0];
        gl_ClearColor((back & 255) / 255.0f, ((back >> 8) & 255) / 255.0f, ((back >> 16) & 255) / 255.0f, 1.0f);
        gl_Clear(K_COLOR_BUFFER_BIT);
    }
    InvalidateSprites(engine);
    // Layers to draw, and the OBJs by priority in OAM order
    bool layerOn[4] = {false};
    bool is3d = engine == 0 && (d & 8) && draw3d != NULL;
    for (int bg = 0; bg < 4; bg++) {
        if (!(d & (0x100u << bg))) {
            continue;
        }
        if (bg == 0 && engine == 0 && (d & 8)) {
            layerOn[0] = draw3d != NULL;
            continue;
        }
        if (!IsText(mode, bg) || (e->bgcnt[bg] & 0x40)) {
            g_g2gl_stats.unsupported++;
            continue;
        }
        PrepareLayer(engine, e, bg);
        layerOn[bg] = true;
    }
    ObjList lists[4] = {{{0}, 0}};
    if (d & 0x1000) {
        for (int i = 0; i < 128; i++) {
            uint16_t a0 = (uint16_t)(e->oam[i * 8] | e->oam[i * 8 + 1] << 8);
            uint16_t a2 = (uint16_t)(e->oam[i * 8 + 4] | e->oam[i * 8 + 5] << 8);
            if ((a0 & 0x300) == 0x200) {
                continue; // hidden
            }
            int kind = (a0 >> 10) & 3;
            if (kind >= 2 || ((a0 >> 14) & 3) == 3 || (a0 & 0x1000)) {
                g_g2gl_stats.unsupported++; // window and bitmap OBJs, the forbidden shape, mosaic
                if (kind >= 2 || ((a0 >> 14) & 3) == 3) {
                    continue;
                }
            }
            ObjList *l = &lists[(a2 >> 10) & 3];
            l->index[l->count++] = (uint8_t)i;
            g_g2gl_stats.sprites++;
        }
    }
    const int effect = (e->bldcnt >> 6) & 3;
    const int eva = (e->bldalpha & 31) > 16 ? 16 : (e->bldalpha & 31);
    const int evb = ((e->bldalpha >> 8) & 31) > 16 ? 16 : ((e->bldalpha >> 8) & 31);
    if (effect >= 2 && e->evy) {
        g_g2gl_stats.unsupported++;
    }
    for (int prio = 3; prio >= 0; prio--) {
        for (int bg = 3; bg >= 0; bg--) {
            if (!layerOn[bg] || (e->bgcnt[bg] & 3) != prio) {
                continue;
            }
            if (bg == 0 && is3d) {
                Flush();
                draw3d(ctx);
                Begin2d(sx, sy, scale);
                continue;
            }
            bool first = effect == 1 && (e->bldcnt & (1u << bg));
            UseBlend(first ? (evb >= 16 ? 1 : 2) : 0);
            DrawLayer(engine, e, bg, sx, sy, scale, first ? (uint8_t)(eva * 255 / 16) : 255);
            UseBlend(0);
        }
        if (lists[prio].count) {
            DrawSprites(engine, e, &lists[prio], sx, sy, scale);
        }
    }
    // Master brightness: up to white or down to black
    {
        int mb = (e->masterBright >> 14) & 3, f = e->masterBright & 31;
        if (f > 16) {
            f = 16;
        }
        if ((mb == 1 || mb == 2) && f > 0) {
            Flush();
            gl_Disable(K_TEXTURE_2D);
            sTextured = false;
            UseBlend(2);
            const float xy[8] = {(float)sx, (float)sy, (float)(sx + 256 * scale), (float)sy,
                                 (float)(sx + 256 * scale), (float)(sy + 192 * scale), (float)sx,
                                 (float)(sy + 192 * scale)};
            const float st[8] = {0};
            Quad(xy, st, mb == 1 ? 255 : 0, (uint8_t)(f * 255 / 16));
            Flush();
            UseBlend(0);
            gl_Enable(K_TEXTURE_2D);
            sTextured = true;
        }
    }
done:
    Flush();
    gl_Disable(K_SCISSOR_TEST);
    memset(sDirty[engine], 0, sizeof sDirty[engine]);
    memset(sAnyDirty[engine], 0, sizeof sAnyDirty[engine]);
}
