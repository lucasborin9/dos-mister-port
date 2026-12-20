// Replays a GX capture (scripts/wsl/gx_capture.sh) into NitroSDK-PC's geometry
// engine and software renderer, times each frame, and compares every rendered
// frame with the one melonDS drew in the capture.
//   gxreplay <capture.dosgx> [dump_frame] [dump_prefix]
// Writes <prefix>-nitro.ppm and <prefix>-melonds.ppm for dump_frame (default 60).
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

enum { GXCAP_REG = 1, GXCAP_FIFO = 2, GXCAP_VBLANK = 3, GXCAP_RENDER = 4,
       GXCAP_CHUNK = 5, GXCAP_REF = 6, GXCAP_INIT = 7 };
#define CHUNK 4096u
#define IO(addr) ((volatile void *)(uintptr_t)(addr))

static const uint8_t *sp, *se;
static void need(size_t n) {
    if ((size_t)(se - sp) < n) { fprintf(stderr, "truncated capture\n"); exit(1); }
}
static uint8_t u8(void) { need(1); return *sp++; }
static uint32_t u32(void) { need(4); uint32_t v; memcpy(&v, sp, 4); sp += 4; return v; }
static const uint8_t *bytes(size_t n) { need(n); const uint8_t *p = sp; sp += n; return p; }

// ---- polygon statistics (GXSTATS=1) ----------------------------------------
static struct {
    unsigned long long polys, quads, rect, rect_flat_z, rect_flat_w, rect_flat_rgb, rect_axis_tex,
        fast, translucent, clipped, untextured, modes[4], formats[8], alpha[32], frames;
    unsigned long long fast_frames;
} S;
static int feq(float a, float b) { float d = a - b; return d < 1e-4f && d > -1e-4f; }
static void stats_list(const Gpu3dPolygonList *L) {
    int frame_fast = 1;
    S.frames++;
    for (int i = 0; i < L->count; i++) {
        const Gpu3dPolygon *p = &L->polygons[i];
        const Gpu3dVertex *v = p->vertices;
        S.polys++;
        S.modes[(p->attr >> 4) & 3]++;
        S.formats[(p->texImage >> 26) & 7]++;
        S.alpha[(p->attr >> 16) & 31]++;
        if (p->translucent) S.translucent++;
        if (((p->texImage >> 26) & 7) == 0) S.untextured++;
        int fast = 0;
        if (p->vertexCount != 4) { S.clipped++; frame_fast = 0; continue; }
        S.quads++;
        /* axis-aligned rectangle: each edge horizontal or vertical */
        int rect = 1;
        for (int k = 0; k < 4; k++) {
            const Gpu3dVertex *a = &v[k], *b = &v[(k + 1) & 3];
            if (!feq(a->x, b->x) && !feq(a->y, b->y)) rect = 0;
        }
        if (rect) {
            S.rect++;
            int fz = 1, fw = 1, frgb = 1, ftex = 1;
            for (int k = 1; k < 4; k++) {
                fz &= feq(v[k].z, v[0].z); fw &= feq(v[k].w, v[0].w);
                frgb &= feq(v[k].r, v[0].r) && feq(v[k].g, v[0].g) && feq(v[k].b, v[0].b);
            }
            for (int k = 0; k < 4; k++) {   /* s follows x only, t follows y only */
                const Gpu3dVertex *a = &v[k], *b = &v[(k + 1) & 3];
                if (feq(a->x, b->x) && !feq(a->s, b->s)) ftex = 0;
                if (feq(a->y, b->y) && !feq(a->t, b->t)) ftex = 0;
            }
            S.rect_flat_z += fz; S.rect_flat_w += fw; S.rect_flat_rgb += frgb; S.rect_axis_tex += ftex;
            fast = fz && fw && frgb && ftex;
        }
        S.fast += fast;
        if (!fast) frame_fast = 0;
    }
    S.fast_frames += frame_fast;
}
static void stats_print(void) {
    if (!S.frames) return;
    double n = (double)S.polys;
    printf("polygons/frame %.0f: quads %.1f%%, clipped/other %.1f%%\n", n / S.frames, 100 * S.quads / n, 100 * S.clipped / n);
    printf("  screen-aligned rectangles %.1f%% (flat depth %.1f%%, flat w %.1f%%, flat colour %.1f%%, axis texture %.1f%%)\n",
           100 * S.rect / n, 100 * S.rect_flat_z / n, 100 * S.rect_flat_w / n, 100 * S.rect_flat_rgb / n, 100 * S.rect_axis_tex / n);
    printf("  fast-path candidates %.1f%%; frames where every polygon qualifies %llu/%llu\n", 100 * S.fast / n, S.fast_frames, S.frames);
    printf("  translucent %.1f%%, untextured %.1f%%; modes modulate/decal/toon/shadow %llu/%llu/%llu/%llu\n",
           100 * S.translucent / n, 100 * S.untextured / n, S.modes[0], S.modes[1], S.modes[2], S.modes[3]);
    printf("  texture formats (0 none,1 A3I5,2 pal4,3 pal16,4 pal256,5 4x4,6 A5I3,7 direct):");
    for (int i = 0; i < 8; i++) printf(" %llu", S.formats[i]);
    printf("\n  polygon alpha 0..31:");
    for (int i = 0; i < 32; i++) if (S.alpha[i]) printf(" %d:%llu", i, S.alpha[i]);
    printf("\n  DISP3DCNT at end: 0x%04x\n", *(volatile uint16_t *)IO(0x04000060u));
}

extern double g_dos_render_phase[4];
extern unsigned long long g_dos_gl_stats[4];   /* GL renderer: frames, draws, polygons, texture uploads */
extern double g_dos_gl_issue_seconds;
extern int g_dos_gl_ready;
extern unsigned long long g_dos_render_count[6];   /* NitroSDK-PC renderer stages (dos-mister patch) */

static double now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

static void store(volatile void *p, uint32_t value, unsigned width) {
    if (width == 1) *(volatile uint8_t *)p = (uint8_t)value;
    else if (width == 2) *(volatile uint16_t *)p = (uint16_t)value;
    else *(volatile uint32_t *)p = value;
}

// A register write as the game's own store would make it on NitroSDK-PC: the 3D
// engine's ports and FIFO take it through a slot, other registers are memory.
static void reg_write(uint32_t addr, uint32_t value, unsigned width) {
    void *slot = pc_gpu3d_register_access(addr);
    store(slot ? slot : IO(addr), value, width);
}

// Textures and palettes as the capture's flat views: VRAM A-D as texture slots
// 0-3, E as palette slots 0-3, F and G as palette slots 4 and 5.
static void setup_banks(void) {
    static const uint8_t cnt[7] = {0x83, 0x8B, 0x93, 0x9B, 0x83, 0x93, 0x9B};
    for (int i = 0; i < 7; i++) {
        pc_gpu3d_register_access(0x04000240u + i);
        *(volatile uint8_t *)IO(0x04000240u + i) = cnt[i];
    }
    pc_vram_sync();
}

static void apply_chunk(uint8_t which, uint32_t off, const uint8_t *data) {
    uint8_t *dst = NULL;
    if (which == 0) {
        dst = pc_vram_bank((PcVramBank)(PC_VRAM_A + (off >> 17))) + (off & 0x1ffffu);
    } else {
        uint32_t slot = off >> 14;
        if (slot < 4) dst = pc_vram_bank(PC_VRAM_E) + off;
        else if (slot == 4) dst = pc_vram_bank(PC_VRAM_F) + (off & 0x3fffu);
        else if (slot == 5) dst = pc_vram_bank(PC_VRAM_G) + (off & 0x3fffu);
    }
    if (dst) memcpy(dst, data, CHUNK);
}

static void apply_init(void) {
    uint32_t disp = u32();
    uint8_t alpha = u8();
    const uint8_t *toon = bytes(64), *edge = bytes(16);
    uint32_t fog_color = u32(), fog_offset = u32();
    const uint8_t *fog_table = bytes(32);
    uint32_t clear1 = u32(), clear2 = u32();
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

// melonDS colour buffer: 6-bit R/G/B in bytes 0-2, 5-bit alpha in byte 3.
// NitroSDK-PC line: 15-bit colour in bits 0-14, 5-bit alpha in bits 16-20.
static uint32_t melon_to_nitro(uint32_t m) {
    uint32_t a = (m >> 24) & 0x1f;
    if (a == 0) return 0;
    uint32_t r = (m & 0x3f) >> 1, g = ((m >> 8) & 0x3f) >> 1, b = ((m >> 16) & 0x3f) >> 1;
    return r | g << 5 | b << 10 | a << 16;
}

static void write_ppm(const char *path, const uint32_t *px) {
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n256 192\n255\n");
    for (int i = 0; i < 256 * 192; i++) {
        uint32_t c = px[i];
        uint8_t rgb[3] = {(uint8_t)((c & 31) << 3), (uint8_t)(((c >> 5) & 31) << 3), (uint8_t)(((c >> 10) & 31) << 3)};
        if (((c >> 16) & 31) == 0) rgb[0] = rgb[1] = rgb[2] = 0;
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: %s <capture.dosgx> [dump_frame] [dump_prefix]\n", argv[0]); return 2; }
    const int dump_frame = argc > 2 ? atoi(argv[2]) : 60;
    const char *prefix = argc > 3 ? argv[3] : "gxreplay";
    int fd = open(argv[1], O_RDONLY);
    struct stat st;
    if (fd < 0 || fstat(fd, &st) != 0) { perror(argv[1]); return 1; }
    uint8_t *base = malloc((size_t)st.st_size);
    if (!base) { fprintf(stderr, "out of memory\n"); return 1; }
    for (size_t got = 0; got < (size_t)st.st_size;) {
        ssize_t n = read(fd, base + got, (size_t)st.st_size - got);
        if (n <= 0) { perror("read"); return 1; }
        got += (size_t)n;
    }
    sp = base; se = base + st.st_size;
    if (memcmp(bytes(8), "DOSGX1\0\0", 8) != 0) { fprintf(stderr, "not a GX capture\n"); return 1; }

    if (!pc_memmap_init()) { fprintf(stderr, "the DS's memory could not be mapped\n"); return 1; }
    if (!pc_vram_init()) { fprintf(stderr, "VRAM init failed\n"); return 1; }
    pc_gpu3d_init();
    setup_banks();

    static uint32_t nitro[256 * 192], melon[256 * 192];
    const char *renderer_env = getenv("NITROSDK_PC_RENDERER");
    int gl_renderer = renderer_env && strcmp(renderer_env, "gl") == 0 && g_dos_gl_ready;
    int flip_state = 0;   // 0 undecided, 1 as read, 2 flipped
    int frames = 0;
    double geom = 0, render = 0, render_max = 0, t_geom = 0, t_chunks = 0, t_frame_start = 0;
    unsigned long long px_total = 0, px_exact = 0, px_close = 0, px_coverage = 0;
    unsigned long long reg_writes = 0, fifo_words = 0;
    int frames_exact = 0;

    while (sp < se) {
        uint8_t type = u8();
        switch (type) {
        case GXCAP_INIT: apply_init(); break;
        case GXCAP_REG: {
            uint32_t addr = u32(), value = u32();
            unsigned width = u8();
            reg_write(addr, value, width);
            reg_writes++;
            break;
        }
        case GXCAP_FIFO: {
            uint32_t n = u32();
            const uint8_t *w = bytes((size_t)n * 4);
            pc_gpu3d_register_access(0x04000600u);   // takes a pending slot's word first
            for (uint32_t i = 0; i < n; i++) { uint32_t v; memcpy(&v, w + i * 4, 4); pc_gpu3d_fifo_write(v); }
            fifo_words += n;
            break;
        }
        case GXCAP_CHUNK: {
            uint8_t which = u8();
            uint32_t off = u32();
            double t = now();
            apply_chunk(which, off, bytes(CHUNK));
            t_chunks += now() - t;
            break;
        }
        case GXCAP_VBLANK: pc_gpu3d_flush(); break;
        case GXCAP_RENDER: {
            pc_gpu3d_flush();
            double t = now();
            if (t_frame_start > 0) t_geom += t - t_frame_start - t_chunks;   // replaying the frame's commands
            t_chunks = 0;
            pc_gpu3d_vblank();
            if (getenv("GXSTATS") && pc_gpu3d_rendered) stats_list(pc_gpu3d_rendered);
            pc_gpu3d_finish();
            double dt = now() - t;
            render += dt;
            if (dt > render_max) render_max = dt;
            for (int y = 0; y < 192; y++) memcpy(nitro + y * 256, pc_gpu3d_line(y), 256 * 4);
            break;
        }
        case GXCAP_REF: {
            const uint8_t *ref = bytes(256 * 192 * 4);
            int exact_frame = 1;
            for (int i = 0; i < 256 * 192; i++) {
                uint32_t m; memcpy(&m, ref + i * 4, 4);
                melon[i] = melon_to_nitro(m);
            }
            // A GPU's read-back may come upside down: decided once, on the first frame with enough drawn, by
            // which way up its coverage matches melonDS's better
            if (gl_renderer && flip_state == 0) {
                long drawn = 0, same = 0, same_flipped = 0;
                for (int i = 0; i < 256 * 192; i++) {
                    int y = i / 256, x = i % 256;
                    int m = melon[i] != 0;
                    drawn += m;
                    same += m == ((nitro[i] & 0x1f7fffu) != 0);
                    same_flipped += m == ((nitro[(191 - y) * 256 + x] & 0x1f7fffu) != 0);
                }
                if (drawn > 2000) {
                    flip_state = same_flipped > same + 2000 ? 2 : 1;
                    if (flip_state == 2) printf("gl read-back is upside down: flipping it\n");
                }
            }
            if (flip_state == 2) {
                static uint32_t row[256];
                for (int y = 0; y < 96; y++) {
                    memcpy(row, nitro + y * 256, sizeof row);
                    memcpy(nitro + y * 256, nitro + (191 - y) * 256, sizeof row);
                    memcpy(nitro + (191 - y) * 256, row, sizeof row);
                }
            }
            for (int i = 0; i < 256 * 192; i++) {
                uint32_t n = nitro[i] & 0x1f7fffu;
                px_total++;
                if ((melon[i] != 0) == (n != 0)) px_coverage++;
                if (n == melon[i]) { px_exact++; px_close++; continue; }
                exact_frame = 0;
                int ok = ((n >> 16) & 31) && ((melon[i] >> 16) & 31);
                for (int s = 0; ok && s < 15; s += 5) {
                    int d = (int)((n >> s) & 31) - (int)((melon[i] >> s) & 31);
                    if (d < -1 || d > 1) ok = 0;
                }
                if (ok) px_close++;
            }
            frames_exact += exact_frame;
            if (frames == dump_frame) {
                char path[512];
                snprintf(path, sizeof path, "%s-nitro.ppm", prefix); write_ppm(path, nitro);
                snprintf(path, sizeof path, "%s-melonds.ppm", prefix); write_ppm(path, melon);
            }
            geom += t_geom; t_geom = 0;
            frames++;
            t_frame_start = now();
            break;
        }
        default:
            fprintf(stderr, "bad record type %u at offset %ld\n", type, (long)(sp - 1 - base));
            return 1;
        }
    }
    if (!frames) { fprintf(stderr, "no frames\n"); return 1; }
    stats_print();
    printf("render stages ms/frame: clear %.2f, opaque %.2f, translucent %.2f, finish %.2f\n",
           g_dos_render_phase[0] * 1e3 / frames, g_dos_render_phase[1] * 1e3 / frames,
           g_dos_render_phase[2] * 1e3 / frames, g_dos_render_phase[3] * 1e3 / frames);
    if (g_dos_render_count[4])
        printf("fast path per frame: %.0f rects, %.0f other polygons; pixels tested %.0f, hidden %.0f, transparent %.0f, drawn %.0f\n",
               (double)g_dos_render_count[4] / frames, (double)g_dos_render_count[5] / frames,
               (double)g_dos_render_count[0] / frames, (double)g_dos_render_count[1] / frames,
               (double)g_dos_render_count[2] / frames, (double)g_dos_render_count[3] / frames);
    if (g_dos_gl_stats[0]) {
        double f = (double)g_dos_gl_stats[0];
        printf("gl renderer per frame: %.2f ms issuing on this thread, %.0f draws, %.0f polygons, %.2f texture uploads (%llu in all)\n",
               g_dos_gl_issue_seconds * 1e3 / f, g_dos_gl_stats[1] / f, g_dos_gl_stats[2] / f,
               g_dos_gl_stats[3] / f, g_dos_gl_stats[3]);
    }
    printf("frames %d  register writes %llu  fifo words %llu\n", frames, reg_writes, fifo_words);
    printf("nitrosdk-pc render: %.2f ms/frame avg, %.2f ms max\n", render * 1e3 / frames, render_max * 1e3);
    printf("nitrosdk-pc geometry (command intake): %.2f ms/frame\n", geom * 1e3 / (frames > 1 ? frames - 1 : 1));
    printf("vs melonDS: %.2f%% pixels identical, %.2f%% within 1 step per channel, %.2f%% same coverage, %d/%d frames identical\n",
           100.0 * px_exact / px_total, 100.0 * px_close / px_total, 100.0 * px_coverage / px_total, frames_exact, frames);
    return 0;
}
