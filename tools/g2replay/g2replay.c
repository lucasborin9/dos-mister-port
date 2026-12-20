// Replays a 2D capture (scripts/wsl/g2_capture.sh, DOS_G2_CAPTURE) through the GPU 2D renderer (port/gl2d), with
// the 3D capture of the same run (DOS_GX_CAPTURE) through NitroSDK-PC's geometry engine and the GL 3D renderer
// (port/gl3d) drawn at BG0's place in the same frame. Times each frame and, when asked, reads the screens back and
// compares them with the frames the recomp's CPU 2D drew in the capture.
//
//   g2replay <capture.dosg2> [capture.dosgx]
// Environment:
//   DOS_G2_COMPARE=1        read back and compare with the capture's frames (PC; Pinedra reads lag a frame)
//   DOS_G2_DUMP=<n>         with DOS_G2_COMPARE, write g2replay-<n>.ppm: ours left, the capture's right
//   DOS_G2_GX_SKIP=<n>      3D frames to drop before the first 2D frame, to line the two captures up (default 0)
//   DOS_G2_ALWAYS_DECODE=1  decode every BG layer every frame (the worst case of a room streaming its maps)
//   DOS_G2_NO_3D=1          leave the 3D capture out (2D alone)
//   DOS_GL_SCALE, DOS_GL_BACKEND  as for port/gl3d/gpu3d_gl.c
// The captures hold game data from the user's ROM; they and the dumps stay out of the repository.
#include "gpu2d_gl.h"
#include "gpu3d.h"
#include "gpu3d_internal.h"
#include "memmap.h"
#include "vram.h"

#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

void dos_gl3d_set_composite(int on);
void *dos_gl_proc(const char *name);
void dos_gl_swap(void);
int dos_gl_scale(void);
void dos_gl_window_size(int *w, int *h);
extern int g_dos_gl_ready;
extern unsigned long long g_dos_gl_stats[4];

static double now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

typedef struct Stream {
    const uint8_t *p, *end, *base;
} Stream;
static void need(Stream *s, size_t n) {
    if ((size_t)(s->end - s->p) < n) {
        fprintf(stderr, "truncated capture\n");
        exit(1);
    }
}
static uint8_t u8(Stream *s) { need(s, 1); return *s->p++; }
static uint16_t u16(Stream *s) { need(s, 2); uint16_t v; memcpy(&v, s->p, 2); s->p += 2; return v; }
static uint32_t u32(Stream *s) { need(s, 4); uint32_t v; memcpy(&v, s->p, 4); s->p += 4; return v; }
static const uint8_t *bytes(Stream *s, size_t n) { need(s, n); const uint8_t *p = s->p; s->p += n; return p; }

static Stream map_file(const char *path, const char *magic) {
    int fd = open(path, O_RDONLY);
    struct stat st;
    if (fd < 0 || fstat(fd, &st) != 0) {
        perror(path);
        exit(1);
    }
    void *m = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    if (m == MAP_FAILED) {
        perror("mmap");
        exit(1);
    }
    close(fd);
    Stream s = {m, (const uint8_t *)m + st.st_size, m};
    if (memcmp(bytes(&s, 8), magic, 8) != 0) {
        fprintf(stderr, "%s: not the capture expected\n", path);
        exit(1);
    }
    return s;
}

// ---- The 2D capture ----------------------------------------------------------------------------------------------
enum { G2CAP_FRAME = 1, G2CAP_CHUNK = 2, G2CAP_REGS = 3, G2CAP_REF = 4, G2CAP_MIDCHUNK = 5 };
#define G2CHUNK 1024u
#pragma pack(push, 1)
typedef struct G2capRegs {
    uint32_t dispcnt;
    uint16_t bgcnt[4], bgx[4], bgy[4];
    int16_t pa[2], pb[2], pc[2], pd[2];
    int32_t refx[2], refy[2];
    uint8_t win[12];
    uint8_t mosaic[4];
    uint16_t bldcnt, bldalpha;
    uint8_t evy;
    uint16_t master_bright;
    uint32_t capture;
} G2capRegs;
#pragma pack(pop)

static uint8_t sBgA[0x80000], sBgB[0x20000], sObjA[0x40000], sObjB[0x20000];
static uint8_t sBgExt[2][0x8000], sObjExt[2][0x2000], sPal[0x800], sOam[0x800];
static G2glEngine sE[2];
static G2capRegs sPendingRegs[2];
static int sPending[2];

static void set_regs(int e, const G2capRegs *r) {
    G2glEngine *g = &sE[e];
    g->dispcnt = r->dispcnt;
    memcpy(g->bgcnt, r->bgcnt, sizeof g->bgcnt);
    memcpy(g->bgx, r->bgx, sizeof g->bgx);
    memcpy(g->bgy, r->bgy, sizeof g->bgy);
    g->bldcnt = r->bldcnt;
    g->bldalpha = r->bldalpha;
    g->evy = r->evy;
    g->masterBright = r->master_bright;
}

static void apply_chunk(unsigned region, uint32_t off, const uint8_t *data) {
    static const struct { uint8_t *mem; uint32_t size; int engine, kind; } R[10] = {
        {sBgA, sizeof sBgA, 0, G2GL_BG},           {sBgB, sizeof sBgB, 1, G2GL_BG},
        {sObjA, sizeof sObjA, 0, G2GL_OBJ},        {sObjB, sizeof sObjB, 1, G2GL_OBJ},
        {sBgExt[0], 0x8000, 0, G2GL_BGEXT},        {sBgExt[1], 0x8000, 1, G2GL_BGEXT},
        {sObjExt[0], 0x2000, 0, G2GL_OBJEXT},      {sObjExt[1], 0x2000, 1, G2GL_OBJEXT},
        {sPal, sizeof sPal, -1, G2GL_PAL},         {sOam, sizeof sOam, -1, G2GL_OAM},
    };
    if (region >= 10 || off + G2CHUNK > R[region].size) {
        fprintf(stderr, "bad chunk %u at %u\n", region, off);
        exit(1);
    }
    memcpy(R[region].mem + off, data, G2CHUNK);
    for (uint32_t o = off; o < off + G2CHUNK;) {
        // Palette and OAM: 1 KiB per engine
        int engine = R[region].engine >= 0 ? R[region].engine : (int)(o >> 10);
        uint32_t local = R[region].engine >= 0 ? o : (o & 0x3ff);
        uint32_t n = R[region].engine >= 0 ? G2CHUNK : 0x400 - local;
        g2gl_dirty(engine, R[region].kind, local, n);
        o += n;
    }
}

typedef struct G2Frame {
    uint32_t number;
    uint16_t powcnt;
    const uint8_t *ref;
    int midRegs, midChunks;
} G2Frame;

// The recomp starts frame k+1 (its FRAME record and memory) before it finishes frame k, so frame k's picture (REF)
// follows frame k+1's memory. This finds it without applying anything: NULL at the capture's end.
static const uint8_t *peek_ref(const Stream *s) {
    Stream q = *s;
    if (q.p >= q.end || *q.p != G2CAP_FRAME || (size_t)(q.end - q.p) < 7) {
        return NULL;
    }
    q.p += 7;
    while ((size_t)(q.end - q.p) >= 1) {
        uint8_t tag = *q.p;
        if (tag == G2CAP_CHUNK && (size_t)(q.end - q.p) >= 6 + G2CHUNK) {
            q.p += 6 + G2CHUNK;
        } else if (tag == G2CAP_REF && (size_t)(q.end - q.p) >= 1 + 2 * 256 * 192 * 4) {
            return q.p + 1;
        } else {
            return NULL;
        }
    }
    return NULL;
}

// Reads one frame, up to the next FRAME record: its memory and its first line's registers are applied; registers
// changed later in the frame are kept for after it is drawn. The picture inside it is the frame before's.
static int next_g2_frame(Stream *s, G2Frame *f) {
    memset(f, 0, sizeof *f);
    for (int e = 0; e < 2; e++) {
        if (sPending[e]) {
            set_regs(e, &sPendingRegs[e]);
            sPending[e] = 0;
        }
    }
    if (s->p >= s->end) {
        return 0;
    }
    if (u8(s) != G2CAP_FRAME) {
        fprintf(stderr, "2D capture out of step\n");
        exit(1);
    }
    f->number = u32(s);
    f->powcnt = u16(s);
    while (s->p < s->end && *s->p != G2CAP_FRAME) {
        uint8_t tag = u8(s);
        if (tag == G2CAP_CHUNK || tag == G2CAP_MIDCHUNK) {
            uint8_t region = u8(s);
            uint32_t off = u32(s);
            apply_chunk(region, off, bytes(s, G2CHUNK));
            f->midChunks += tag == G2CAP_MIDCHUNK;
        } else if (tag == G2CAP_REGS) {
            uint8_t e = u8(s);
            uint16_t line = u16(s);
            G2capRegs r;
            memcpy(&r, bytes(s, sizeof r), sizeof r);
            if (line == 0) {
                set_regs(e & 1, &r);
            } else {
                sPendingRegs[e & 1] = r;
                sPending[e & 1] = 1;
                f->midRegs++;
            }
        } else if (tag == G2CAP_REF) {
            bytes(s, 2 * 256 * 192 * 4); // the frame before's
        } else {
            fprintf(stderr, "bad 2D record %u\n", tag);
            exit(1);
        }
    }
    f->ref = peek_ref(s);
    return 1;
}

// ---- The 3D capture (as tools/gxreplay) ---------------------------------------------------------------------------
enum { GXCAP_REG = 1, GXCAP_FIFO = 2, GXCAP_VBLANK = 3, GXCAP_RENDER = 4, GXCAP_CHUNK = 5, GXCAP_REF = 6,
       GXCAP_INIT = 7 };
#define GXCHUNK 4096u
#define IO(addr) ((volatile void *)(uintptr_t)(addr))

static void store(volatile void *p, uint32_t value, unsigned width) {
    if (width == 1) *(volatile uint8_t *)p = (uint8_t)value;
    else if (width == 2) *(volatile uint16_t *)p = (uint16_t)value;
    else *(volatile uint32_t *)p = value;
}
static void gx_reg_write(uint32_t addr, uint32_t value, unsigned width) {
    void *slot = pc_gpu3d_register_access(addr);
    store(slot ? slot : IO(addr), value, width);
}
static void gx_setup_banks(void) {
    static const uint8_t cnt[7] = {0x83, 0x8B, 0x93, 0x9B, 0x83, 0x93, 0x9B};
    for (int i = 0; i < 7; i++) {
        pc_gpu3d_register_access(0x04000240u + i);
        *(volatile uint8_t *)IO(0x04000240u + i) = cnt[i];
    }
    pc_vram_sync();
}
static void gx_chunk(uint8_t which, uint32_t off, const uint8_t *data) {
    uint8_t *dst = NULL;
    if (which == 0) {
        dst = pc_vram_bank((PcVramBank)(PC_VRAM_A + (off >> 17))) + (off & 0x1ffffu);
    } else {
        uint32_t slot = off >> 14;
        if (slot < 4) dst = pc_vram_bank(PC_VRAM_E) + off;
        else if (slot == 4) dst = pc_vram_bank(PC_VRAM_F) + (off & 0x3fffu);
        else if (slot == 5) dst = pc_vram_bank(PC_VRAM_G) + (off & 0x3fffu);
    }
    if (dst) memcpy(dst, data, GXCHUNK);
}
static void gx_init(Stream *s) {
    uint32_t disp = u32(s);
    uint8_t alpha = u8(s);
    const uint8_t *toon = bytes(s, 64), *edge = bytes(s, 16);
    uint32_t fog_color = u32(s), fog_offset = u32(s);
    const uint8_t *fog_table = bytes(s, 32);
    uint32_t clear1 = u32(s), clear2 = u32(s);
    store(IO(0x04000060u), disp, 2);
    store(IO(0x04000340u), alpha, 1);
    memcpy((void *)IO(0x04000380u), toon, 64);
    memcpy((void *)IO(0x04000330u), edge, 16);
    store(IO(0x04000358u), fog_color, 4);
    store(IO(0x0400035Cu), fog_offset, 2);
    memcpy((void *)IO(0x04000360u), fog_table, 32);
    store(IO(0x04000350u), clear1, 4);
    store(IO(0x04000354u), clear2, 4);
}
// Feeds the 3D capture up to its next render; 0 at its end
static int next_gx_frame(Stream *s) {
    while (s->p < s->end) {
        uint8_t type = u8(s);
        switch (type) {
        case GXCAP_INIT: gx_init(s); break;
        case GXCAP_REG: {
            uint32_t addr = u32(s), value = u32(s);
            gx_reg_write(addr, value, u8(s));
            break;
        }
        case GXCAP_FIFO: {
            uint32_t n = u32(s);
            const uint8_t *w = bytes(s, (size_t)n * 4);
            pc_gpu3d_register_access(0x04000600u);
            for (uint32_t i = 0; i < n; i++) {
                uint32_t v;
                memcpy(&v, w + i * 4, 4);
                pc_gpu3d_fifo_write(v);
            }
            break;
        }
        case GXCAP_CHUNK: {
            uint8_t which = u8(s);
            uint32_t off = u32(s);
            gx_chunk(which, off, bytes(s, GXCHUNK));
            break;
        }
        case GXCAP_VBLANK: pc_gpu3d_flush(); break;
        case GXCAP_RENDER: pc_gpu3d_flush(); return 1;
        case GXCAP_REF: bytes(s, 256 * 192 * 4); break;
        default:
            fprintf(stderr, "bad 3D record %u\n", type);
            exit(1);
        }
    }
    return 0;
}

static double sT3d;
static int sDrew3d;
static void draw3d(void *ctx) {
    (void)ctx;
    sDrew3d = 1;
    double t = now();
    pc_gpu3d_vblank();
    pc_gpu3d_finish();
    sT3d += now() - t;
}

// ---- Comparing with the capture's frames ---------------------------------------------------------------------------
static void (*gl_ReadPixels)(int, int, int, int, unsigned, unsigned, void *);
static void (*gl_PixelStorei)(unsigned, int);
static uint8_t sRead[1024 * 768 * 4];
static uint32_t sOurs[2][256 * 192]; // per screen, 0x00BBGGRR

static void read_screen(int screen, int x, int y, int scale, int winH) {
    int w = 256 * scale, h = 192 * scale;
    gl_PixelStorei(0x0D05, 1);
    gl_ReadPixels(x, winH - y - h, w, h, 0x1908, 0x1401, sRead);
    for (int row = 0; row < 192; row++) {
        const uint8_t *src = sRead + (size_t)(h - 1 - (row * scale + scale / 2)) * w * 4;
        for (int col = 0; col < 256; col++) {
            const uint8_t *p = src + (size_t)(col * scale + scale / 2) * 4;
            sOurs[screen][row * 256 + col] = p[0] | p[1] << 8 | p[2] << 16;
        }
    }
}

static void write_ppm(const char *path, int screen, const uint8_t *ref) {
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n512 192\n255\n");
    for (int y = 0; y < 192; y++) {
        for (int x = 0; x < 256; x++) {
            uint32_t c = sOurs[screen][y * 256 + x];
            uint8_t rgb[3] = {(uint8_t)c, (uint8_t)(c >> 8), (uint8_t)(c >> 16)};
            fwrite(rgb, 1, 3, f);
        }
        for (int x = 0; x < 256; x++) {
            const uint8_t *p = ref + (size_t)(y * 256 + x) * 4; // 0xFFRRGGBB: B G R A in memory
            uint8_t rgb[3] = {p[2], p[1], p[0]};
            fwrite(rgb, 1, 3, f);
        }
    }
    fclose(f);
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s <capture.dosg2> [capture.dosgx]\n", argv[0]);
        return 2;
    }
    Stream g2 = map_file(argv[1], "DOSG2\0\0\0");
    Stream gx = {0};
    const char *no3dEnv = getenv("DOS_G2_NO_3D");
    int haveGx = argc > 2 && !(no3dEnv && *no3dEnv == '1');
    if (haveGx) gx = map_file(argv[2], "DOSGX1\0\0");
    const char *e;
    const int compare = (e = getenv("DOS_G2_COMPARE")) && *e == '1';
    const int dump = (e = getenv("DOS_G2_DUMP")) ? atoi(e) : -1;
    const int gxSkip = (e = getenv("DOS_G2_GX_SKIP")) ? atoi(e) : 0;

    setenv("NITROSDK_PC_RENDERER", "gl", 0);
    if (!pc_memmap_init() || !pc_vram_init()) {
        fprintf(stderr, "the DS's memory could not be mapped\n");
        return 1;
    }
    pc_gpu3d_init();
    if (!g_dos_gl_ready) {
        fprintf(stderr, "no GL context (NITROSDK_PC_RENDERER=gl, Pinedra core or an SDL GL window)\n");
        return 1;
    }
    gx_setup_banks();
    dos_gl3d_set_composite(1);
    if (!g2gl_init()) return 1;
    *(void **)&gl_ReadPixels = dos_gl_proc("glReadPixels");
    *(void **)&gl_PixelStorei = dos_gl_proc("glPixelStorei");
    int winW, winH;
    dos_gl_window_size(&winW, &winH);
    const int scale = dos_gl_scale();
    // Engine A's screen (the 3D one) at the top left at the chosen scale; engine B beside it at 1x, or in the
    // bottom right corner when 2x leaves no room (timing only there)
    const int bx = scale == 1 ? 256 : winW - 256, by = scale == 1 ? 0 : winH - 192;

    for (int i = 0; i < gxSkip && haveGx; i++) {
        next_gx_frame(&gx);
        pc_gpu3d_vblank();
        pc_gpu3d_finish();
    }

    sE[0] = (G2glEngine){sBgA, sizeof sBgA, sObjA, sizeof sObjA, sBgExt[0], sObjExt[0], sPal, sOam};
    sE[1] = (G2glEngine){sBgB, sizeof sBgB, sObjB, sizeof sObjB, sBgExt[1], sObjExt[1], sPal + 0x400, sOam + 0x400};

    G2Frame f;
    int frames = 0, midRegFrames = 0, midChunkFrames = 0, no3d = 0;
    double tWall = 0, tGeom = 0, tIssue = 0, tSwap = 0, tFrameMax = 0, tIssue2dMax = 0;
    unsigned long long pxClose[2] = {0}, pxExact[2] = {0}, pxScreen[2] = {0};
    double t3dBefore = 0;
    while (next_g2_frame(&g2, &f)) {
        double t0 = now();
        int gxReady = haveGx && next_gx_frame(&gx);
        double t1 = now();
        tGeom += t1 - t0;
        t3dBefore = sT3d;
        sDrew3d = 0;
        g2gl_draw(0, &sE[0], 0, 0, scale, gxReady ? draw3d : NULL, NULL);
        g2gl_draw(1, &sE[1], bx, by, 1, NULL, NULL);
        if (gxReady && !sDrew3d) {
            draw3d(NULL); // 3D off this frame: its render still runs, into a screen the next frame clears
            no3d++;
        }
        double t2 = now();
        double issue2d = (t2 - t1) - (sT3d - t3dBefore);
        if (issue2d > tIssue2dMax) tIssue2dMax = issue2d;
        tIssue += t2 - t1;
        if (compare && f.ref) {
            // Engine A shows on the top screen (screen 0) when POWCNT bit 15 is set
            const int screenA = (f.powcnt & 0x8000) ? 0 : 1;
            read_screen(0, 0, 0, scale, winH);
            read_screen(1, bx, by, 1, winH);
            for (int eng = 0; eng < 2; eng++) {
                const int screen = eng == 0 ? screenA : screenA ^ 1;
                const uint8_t *ref = f.ref + (size_t)screen * 256 * 192 * 4;
                for (int i = 0; i < 256 * 192; i++) {
                    uint32_t o = sOurs[eng][i];
                    int dr = (int)(o & 255) - ref[i * 4 + 2], dg = (int)((o >> 8) & 255) - ref[i * 4 + 1],
                        db = (int)((o >> 16) & 255) - ref[i * 4];
                    pxScreen[eng]++;
                    if (!dr && !dg && !db) pxExact[eng]++;
                    if (dr >= -8 && dr <= 8 && dg >= -8 && dg <= 8 && db >= -8 && db <= 8) pxClose[eng]++;
                }
                if (frames == dump) {
                    char path[64];
                    snprintf(path, sizeof path, "g2replay-%d-%c.ppm", dump, 'a' + eng);
                    write_ppm(path, eng, ref);
                }
            }
        }
        double t3 = now();
        dos_gl_swap();
        double t4 = now();
        tSwap += t4 - t3;
        tWall += t4 - t0 - (t3 - t2);
        if (t4 - t0 - (t3 - t2) > tFrameMax) tFrameMax = t4 - t0 - (t3 - t2);
        midRegFrames += f.midRegs > 0;
        midChunkFrames += f.midChunks > 0;
        frames++;
    }
    if (!frames) {
        fprintf(stderr, "no frames\n");
        return 1;
    }
    const double n = frames;
    printf("frames %d (2D frames with mid-frame register changes %d, palette/OAM changes %d; 3D layer off %d)\n",
           frames, midRegFrames, midChunkFrames, no3d);
    printf("per frame, this thread: 2D %.3f ms (max %.3f), 3D render issue %.3f ms, 3D geometry intake %.3f ms, "
           "swap %.3f ms; whole frame %.2f ms avg, %.2f ms max\n",
           (tIssue - sT3d) * 1e3 / n, tIssue2dMax * 1e3, sT3d * 1e3 / n, tGeom * 1e3 / n, tSwap * 1e3 / n,
           tWall * 1e3 / n, tFrameMax * 1e3);
    printf("2D per frame: %.1f sprites, %.1f draws; layer decodes %llu, sprite decodes %llu (%.2f ms in all); "
           "unsupported %llu\n",
           g_g2gl_stats.sprites / n, g_g2gl_stats.draws / n, g_g2gl_stats.layerDecodes, g_g2gl_stats.spriteDecodes,
           g_g2gl_stats.decodeSeconds * 1e3, g_g2gl_stats.unsupported);
    if (g_dos_gl_stats[0])
        printf("3D per frame: %.0f draws, %.0f polygons\n", g_dos_gl_stats[1] / n, g_dos_gl_stats[2] / n);
    if (compare)
        for (int eng = 0; eng < 2; eng++)
            printf("engine %c vs the capture: %.2f%% pixels identical, %.2f%% within 8/255 per channel\n",
                   'A' + eng, 100.0 * pxExact[eng] / pxScreen[eng], 100.0 * pxClose[eng] / pxScreen[eng]);
    return 0;
}
