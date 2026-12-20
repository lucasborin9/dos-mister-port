/* Native replacements for hot ARM9 functions of Dawn of Sorrow (USA).
 *
 * Each function here stands in for one recompiled function. It is registered
 * ahead of the recompiled bank (see tools/native/gen_native_bank.py), works on
 * the same emulated CPU state (g_cpu) and memory bus, and must leave both in
 * exactly the state the original leaves them in ("behaviour matching"):
 * the same bus writes in the same order, the same registers and flags at every
 * point where control can leave, the same stack contents, and the same cycles.
 *
 * Switches (environment):
 *   DOS_NATIVE=0                 every replacement off (A/B runs)
 *   DOS_NATIVE_VERIFY=<addr>     run that function's original and check every
 *                                I/O write against the native computation;
 *                                also measures cycles (02004280 or 02004108)
 * Checked with scripts/wsl/native_check.sh on gameplay savestates.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "runtime_arm.h"

/* Recompiled originals (fallback for mid-function resumes and A/B runs). */
void dosprom_arm9_main_func_02004280(void);
void dosprom_arm9_main_afunc_02004108(void);
void dosprom_arm9_main_afunc_02004210(void);

extern void (*g_dos_bus_write_trace)(uint32_t addr, uint32_t val);

/* ---- switches -------------------------------------------------------------- */
static int native_enabled(void) {
    static int on = -1;
    if (on < 0) { const char* e = getenv("DOS_NATIVE"); on = !(e && e[0] == '0'); }
    return on;
}

static uint32_t verify_target(void) {
    static int init;
    static uint32_t target;
    if (!init) {
        init = 1;
        const char* v = getenv("DOS_NATIVE_VERIFY");
        if (v && v[0]) target = (strcmp(v, "1") == 0) ? 0x02004280u : (uint32_t)strtoul(v, NULL, 16);
        if (target && (target & 0xFF000000u) == 0) target |= 0x02000000u;
    }
    return target;
}

static void announce(const char* name) {
    fprintf(stderr, "[dos-native] %s dispatched (native %s, verify %08x)\n",
            name, native_enabled() ? "on" : "off", (unsigned)verify_target());
}

/* ---- small cycle histograms ------------------------------------------------ */
#define MEASURE_BUCKETS 48
typedef struct {
    const char* name;
    unsigned long long calls, total;
    unsigned long long value[MEASURE_BUCKETS], count[MEASURE_BUCKETS];
} Measure;

static void measure_note(Measure* m, unsigned long long delta) {
    m->calls++;
    m->total += delta;
    for (int i = 0; i < MEASURE_BUCKETS; ++i) {
        if (m->count[i] == 0) { m->value[i] = delta; m->count[i] = 1; return; }
        if (m->value[i] == delta) { m->count[i]++; return; }
    }
}

static void measure_print(const Measure* m) {
    if (!m->calls) return;
    fprintf(stderr, "[dos-native] cycles %s: n=%llu avg=%.2f, most common:", m->name,
            m->calls, (double)m->total / (double)m->calls);
    /* print the 4 most frequent values */
    int shown[4] = {-1, -1, -1, -1};
    for (int k = 0; k < 4; ++k) {
        int best = -1;
        for (int i = 0; i < MEASURE_BUCKETS && m->count[i]; ++i) {
            int used = 0;
            for (int j = 0; j < k; ++j) used |= (shown[j] == i);
            if (!used && (best < 0 || m->count[i] > m->count[best])) best = i;
        }
        if (best < 0) break;
        shown[k] = best;
        fprintf(stderr, " %llu x%llu", m->value[best], m->count[best]);
    }
    fprintf(stderr, "\n");
}

/* ---- shared helpers -------------------------------------------------------- */
static inline int32_t asr32(uint32_t v, unsigned s) { return (int32_t)v >> s; }

/* Same tail as a recompiled `bx lr`: refill cost, then return or dispatch. */
static void native_return_bx(uint32_t source_pc) {
    const uint32_t target = g_cpu.R[14];
    g_cpu.R[15] = target & ((target & 1u) ? ~1u : ~3u);
    if (target & 1u) g_cpu.cpsr |= CPSR_T_BIT; else g_cpu.cpsr &= ~CPSR_T_BIT;
    runtime_tick(arm9_refill_cycles(target));
    if (runtime_unwinding()) return;
    if (runtime_call_should_return(g_cpu.R[15])) return;
    runtime_live_transfer(source_pc, target, NDS_LIVE_TRANSFER_BX);
    runtime_dispatch_with_exchange(target);
}

/* STMDB sp!,{...}: the saved words remain below sp after the matching LDMIA. */
static void native_push_shadow(uint32_t sp, const uint32_t* regs, unsigned n) {
    uint32_t a = sp - 4u * n;
    for (unsigned i = 0; i < n; ++i, a += 4u) bus_write_u32(a, regs[i]);
}

/* NZCV of `cmp a, b`. */
static void set_flags_cmp(uint32_t a, uint32_t b) {
    const uint32_t r = a - b;
    uint32_t f = g_cpu.cpsr & ~(CPSR_N_BIT | CPSR_Z_BIT | CPSR_C_BIT | CPSR_V_BIT);
    if (r & 0x80000000u) f |= CPSR_N_BIT;
    if (r == 0) f |= CPSR_Z_BIT;
    if (a >= b) f |= CPSR_C_BIT;
    if (((a ^ b) & (a ^ r)) & 0x80000000u) f |= CPSR_V_BIT;
    g_cpu.cpsr = f;
}

/* GX geometry command ports. */
#define GX_POLYGON_ATTR   0x040004A4u
#define GX_TEXIMAGE_PARAM 0x040004A8u
#define GX_PLTT_BASE      0x040004ACu
#define GX_NORMAL         0x04000484u
#define GX_TEXCOORD       0x04000488u
#define GX_VTX_16         0x0400048Cu
#define GX_BEGIN          0x04000500u
#define GX_END            0x04000504u

/* ============================================================================
 * 0x02004280: submit one textured quad (one sprite part) to the 3D engine.
 * r0 = x, r1 = y (16-bit), r2 = packed tile index (bits 0-11), horizontal flip
 * (bit 17), vertical flip (bit 18). BEGIN_VTXS(quads), then for four corners
 * TEXCOORD / NORMAL / VTX_16, then END_VTXS. push {r4-r10, lr} ... pop.
 * ==========================================================================*/

/* 246 cycles measured from entry to the END_VTXS write (verify mode) plus about
 * 12 for that last store and the register restore. The return's refill is
 * charged by native_return_bx, as the original's `bx lr` does. */
#define QUAD_CYCLES 258u

typedef struct {
    uint32_t addr[18], val[18];
    uint32_t r1, r2;
    int flip_y;
} Quad;

static void quad_compute(uint32_t a0, uint32_t a1, uint32_t a2, Quad* q) {
    /* Texture coordinates of the tile: column (index & 7) and row (index / 8),
     * each 0x10000 apart in 12.4 fixed point before the final shifts. */
    const uint32_t idx = a2 & 0xFFFu;
    uint32_t row = (uint32_t)(asr32(idx + ((uint32_t)asr32(idx, 2) >> 29), 3)) << 16;
    uint32_t col = (idx & 7u) << 16;
    uint32_t col_end = col + 0x10000u;
    uint32_t row_end = row + 0x10000u;
    const int flip_x = (a2 >> 17) & 1u;
    const int flip_y = (a2 >> 18) & 1u;
    uint32_t half_x = 8u, half_y = 8u;
    if (flip_x) { col -= 0x400u; half_x = 0xFFFFFFF8u; col_end -= 0x400u; }
    if (flip_y) { row -= 0x400u; half_y = 0xFFFFFFF8u; row_end -= 0x400u; }

    /* Corner positions, truncated to signed 16 bits as the original does. */
    const uint32_t xl = (uint32_t)asr32((a0 - half_x) << 16, 16) & 0xFFFFu;
    const uint32_t xh = (uint32_t)asr32((a0 + half_x) << 16, 16) & 0xFFFFu;
    const uint32_t yl = (uint32_t)asr32((a1 - half_y) << 16, 16) & 0xFFFFu;
    const uint32_t yh = (uint32_t)asr32((a1 + half_y) << 16, 16) & 0xFFFFu;

    /* Texture coordinates as signed 16-bit values (s = column, t = row). */
    const uint32_t s0 = (uint32_t)asr32(col << 8, 16) & 0xFFFFu;
    const uint32_t s1 = (uint32_t)asr32(col_end << 8, 16) & 0xFFFFu;
    const uint32_t t0 = (uint32_t)asr32(row << 8, 16) & 0xFFFFu;
    const uint32_t t1 = (uint32_t)asr32(row_end << 8, 16) & 0xFFFFu;
    const uint32_t normal = 0x1FF00000u;

    const uint32_t a[18] = {GX_BEGIN, GX_TEXCOORD, GX_NORMAL, GX_VTX_16, GX_VTX_16,
                            GX_TEXCOORD, GX_NORMAL, GX_VTX_16, GX_VTX_16,
                            GX_TEXCOORD, GX_NORMAL, GX_VTX_16, GX_VTX_16,
                            GX_TEXCOORD, GX_NORMAL, GX_VTX_16, GX_VTX_16, GX_END};
    const uint32_t v[18] = {1u /* quads */,
                            s0 | (t0 << 16), normal, xl | (yl << 16), 0u,
                            s0 | (t1 << 16), normal, xl | (yh << 16), 0u,
                            s1 | (t1 << 16), normal, xh | (yh << 16), 0u,
                            s1 | (t0 << 16), normal, xh | (yl << 16), 0u, 0u};
    for (int i = 0; i < 18; ++i) { q->addr[i] = a[i]; q->val[i] = v[i]; }
    q->r1 = xl | (yh << 16);   /* last value built in r1 */
    q->r2 = yl;                /* r2 = low half of the lower y */
    q->flip_y = flip_y;
}

/* Everything one quad call does except cycles and the return: the stack words
 * its push leaves, the 18 writes, and the registers it leaves (r4-r10 and lr
 * are restored by its pop; lr is whatever the caller's bl set). */
static void quad_apply(const uint32_t regs_r4_r10[7], uint32_t lr, uint32_t sp, const Quad* q) {
    const uint32_t saved[8] = {regs_r4_r10[0], regs_r4_r10[1], regs_r4_r10[2], regs_r4_r10[3],
                               regs_r4_r10[4], regs_r4_r10[5], regs_r4_r10[6], lr};
    native_push_shadow(sp, saved, 8);
    for (int i = 0; i < 18; ++i) bus_write_u32(q->addr[i], q->val[i]);
}

static void quad_native(void) {
    Quad q;
    quad_compute(g_cpu.R[0], g_cpu.R[1], g_cpu.R[2], &q);
    const uint32_t r4_r10[7] = {g_cpu.R[4], g_cpu.R[5], g_cpu.R[6], g_cpu.R[7],
                                g_cpu.R[8], g_cpu.R[9], g_cpu.R[10]};
    quad_apply(r4_r10, g_cpu.R[14], g_cpu.R[13], &q);
    g_cpu.R[0] = GX_END;
    g_cpu.R[1] = q.r1;
    g_cpu.R[2] = q.r2;
    g_cpu.R[3] = GX_NORMAL;
    g_cpu.R[12] = 0x1FF00000u;
    /* Flags from `ands r2, r2, #1` (the vertical flip bit); C and V unchanged. */
    g_cpu.cpsr &= ~(CPSR_N_BIT | CPSR_Z_BIT);
    if (!q.flip_y) g_cpu.cpsr |= CPSR_Z_BIT;
    /* Charge cycles at an instruction boundary: PC on the final `bx lr`, so an
     * interrupt entered by the tick resumes there (registers already final). */
    g_cpu.R[15] = 0x020043F8u;
    runtime_tick(QUAD_CYCLES);
    if (runtime_unwinding()) return;
    native_return_bx(0x020043F8u);
}

/* Verification: the original runs; every I/O write it makes inside the quad
 * code is compared with the list computed for the same call. */
static Quad g_vq;
static int g_vq_next = 18;
static unsigned long long g_vq_calls, g_vq_writes, g_vq_bad, g_vq_incomplete, g_vq_entry;
static Measure g_vq_cycles = {"func_02004280 entry->END_VTXS"};

static void quad_verify_trace(uint32_t addr, uint32_t val) {
    if (g_vq_next >= 18 || g_nds_active != NDS_ARM9) return;
    if (g_cpu.R[15] < 0x02004280u || g_cpu.R[15] >= 0x020043FCu) return;
    if (addr != g_vq.addr[g_vq_next] || val != g_vq.val[g_vq_next]) {
        if (g_vq_bad < 10)
            fprintf(stderr, "[dos-native] MISMATCH quad call %llu write %d: original %08x=%08x, native %08x=%08x\n",
                    g_vq_calls, g_vq_next, (unsigned)addr, (unsigned)val,
                    (unsigned)g_vq.addr[g_vq_next], (unsigned)g_vq.val[g_vq_next]);
        g_vq_bad++;
    }
    g_vq_writes++;
    if (++g_vq_next == 18) measure_note(&g_vq_cycles, g_runtime_cycles - g_vq_entry);
}

static void quad_verify_call(void) {
    if (g_vq_next != 18) g_vq_incomplete++;
    quad_compute(g_cpu.R[0], g_cpu.R[1], g_cpu.R[2], &g_vq);
    g_vq_next = 0;
    g_vq_entry = g_runtime_cycles;
    g_dos_bus_write_trace = quad_verify_trace;
    if ((++g_vq_calls & 0xFFFFu) == 0) {
        fprintf(stderr, "[dos-native] verify func_02004280: calls=%llu writes=%llu mismatches=%llu incomplete=%llu\n",
                g_vq_calls, g_vq_writes, g_vq_bad, g_vq_incomplete);
        measure_print(&g_vq_cycles);
    }
    dosprom_arm9_main_func_02004280();
}

void dosnative_arm9_func_02004280(void) {
    static int announced;
    if (!announced) { announced = 1; announce("func_02004280"); }
    if (g_cpu.R[15] != 0x02004280u || !native_enabled()) {
        dosprom_arm9_main_func_02004280();
        return;
    }
    if (verify_target() == 0x02004280u) { quad_verify_call(); return; }
    /* Like the original's first instruction: give the scheduler its turn first
     * (it re-enters here, at the entry, later). */
    if (runtime_should_yield()) return;
    quad_native();
}

/* ============================================================================
 * 0x02004108: inner loop of the sprite renderer (func_02003e78), one sprite
 * tile per iteration. Body 0x02004108-0x020041FC (ends with bl 0x02004280),
 * increment block 0x02004200 (r5 += 16, r8 += 1, loop while r8 < r7), exit to
 * 0x02004210. Live state: r4 = y, r5 = x offset, r6 = row base, r7 = end
 * column, r8 = column, r9 = sprite, r10 = x base, r11 = tile map, and stack
 * locals [sp+0x0c] tile table, [sp+0x18] palette base, [sp+0x1c] map width,
 * [sp+0x28] texture flags, [sp+0x2c] palette shift.
 * ==========================================================================*/
#define LOOP_ENTRY 0x02004108u
#define LOOP_INC   0x02004200u
#define LOOP_EXIT  0x02004210u
#define SPRITE_GLOBALS 0x0208AC20u   /* literal at 0x0200424C */

enum { PATH_NEG = 0, PATH_PAST_WIDTH = 1, PATH_EMPTY = 2, PATH_DRAWN = 3, PATH_COUNT = 4 };

/* Cycles of one iteration per path, measured in verify mode (DOS_NATIVE_VERIFY=
 * 02004108), deterministic in every uninterrupted sample: from loop head to the
 * next loop head (taken back-edge) and from loop head to the exit block (last
 * iteration, branch not taken). A drawn iteration includes the quad call.
 * 0 = never seen in the test scenes: that iteration runs the original code. */
static const uint32_t kLoopCycles[PATH_COUNT]     = {0u, 0u, 27u, 398u};
static const uint32_t kLoopExitCycles[PATH_COUNT] = {0u, 0u, 24u, 395u};

typedef struct {
    uint32_t r[16];           /* r0-r15 as the original would hold them */
    uint32_t cpsr;
} Regs;

typedef struct {
    int path;
    uint32_t w_addr[3], w_val[3];   /* POLYGON_ATTR, TEXIMAGE_PARAM, PLTT_BASE */
    Quad quad;
} LoopStep;

/* One iteration of the body, from the loop head to the bl (or to the skip
 * branch), updating x as the original's registers. Reads guest memory only. */
static void loop_body(Regs* x, LoopStep* st) {
    uint32_t* r = x->r;
    const uint32_t sp = r[13];
    if ((int32_t)r[8] < 0) { st->path = PATH_NEG; return; }
    r[0] = bus_read_u32(sp + 0x1Cu);
    if ((int32_t)r[8] >= (int32_t)r[0]) { st->path = PATH_PAST_WIDTH; return; }
    r[0] = (r[8] + r[6]) << 1;
    r[0] = bus_read_u16(r[11] + r[0]);
    r[1] = r[0] & 0x3FFFu;
    if (r[1] == 0) { st->path = PATH_EMPTY; return; }
    st->path = PATH_DRAWN;
    r[2] = r[1] - 1u;
    r[1] = bus_read_u32(sp + 0x0Cu);
    r[3] = bus_read_u16(r[9] + 0x5Cu);
    r[2] = bus_read_u32(r[1] + (r[2] << 2));
    r[1] = (uint32_t)asr32(r[0], 14) & 1u;
    if (r[1]) r[2] ^= 0x20000u;                       /* horizontal flip */
    const uint32_t vflip = (uint32_t)asr32(r[0], 15) & 1u;
    r[0] = 0xFFFu;
    if (vflip) r[2] ^= 0x40000u;                      /* vertical flip */
    r[1] = r[0] & (r[2] >> 24);
    r[0] = bus_read_u16(r[9] + 0x6Cu);
    r[12] = bus_read_u32(r[9] + 0x54u);
    r[3] |= 0xC2u;
    r[1] = r[1] - r[0];
    r[0] = bus_read_u32(sp + 0x18u);
    r[14] = bus_read_u32(r[9] + 0x58u);
    r[3] |= r[12] << 24;
    r[12] = r[3] | (r[14] << 16);
    r[3] = GX_POLYGON_ATTR;
    r[1] = r[0] + r[1];
    st->w_addr[0] = GX_POLYGON_ATTR; st->w_val[0] = r[12];
    r[3] = SPRITE_GLOBALS;
    r[0] = r[2] >> 12;
    r[12] = bus_read_u32(r[3]);
    r[0] &= 0x1Fu;
    r[0] = r[12] + (r[0] << 2);
    r[0] += 0x36000u;
    r[3] = r[10] + 8u;
    r[14] = bus_read_u32(r[9] + 0x44u);
    r[0] = bus_read_u32(r[0] + 0xF88u);
    r[3] = r[3] + r[5];
    r[12] = r[14] + r[0];
    r[0] = bus_read_u32(sp + 0x28u);
    r[12] = r[0] | (r[12] >> 3);
    r[0] = 0x62400000u;
    r[12] |= r[0];
    r[0] = GX_TEXIMAGE_PARAM;
    st->w_addr[1] = GX_TEXIMAGE_PARAM; st->w_val[1] = r[12];
    r[0] = r[3] << 16;
    r[12] = bus_read_u32(r[9] + 0x48u);
    r[3] = r[4] << 16;
    r[12] = r[12] + (r[1] << 5);
    r[1] = bus_read_u32(sp + 0x2Cu);
    r[0] = (uint32_t)asr32(r[0], 16);
    {   const uint32_t sh = r[1] & 0xFFu;               /* lsr by register */
        r[12] = sh >= 32u ? 0u : (r[12] >> sh); }
    r[1] = GX_PLTT_BASE;
    st->w_addr[2] = GX_PLTT_BASE; st->w_val[2] = r[12];
    r[1] = (uint32_t)asr32(r[3], 16);
    /* bl 0x02004280 with r0 = x, r1 = y, r2 = packed tile */
    quad_compute(r[0], r[1], r[2], &st->quad);
}

/* After the bl: registers the quad leaves, then the increment block. */
static void loop_after_body(Regs* x, const LoopStep* st) {
    uint32_t* r = x->r;
    if (st->path == PATH_DRAWN) {
        r[14] = LOOP_INC;                 /* bl return address, restored by the quad's pop */
        r[0] = GX_END;
        r[1] = st->quad.r1;
        r[2] = st->quad.r2;
        r[3] = GX_NORMAL;
        r[12] = 0x1FF00000u;
    }
    r[5] += 0x10u;
    r[8] += 1u;
}

static void regs_load(Regs* x) { memcpy(x->r, g_cpu.R, sizeof x->r); x->cpsr = g_cpu.cpsr; }
static void regs_store(const Regs* x) { memcpy(g_cpu.R, x->r, sizeof x->r); g_cpu.cpsr = x->cpsr; }

static void loop_native(void) {
    Regs x;
    regs_load(&x);
    for (;;) {
        /* Loop head: the original checks for a scheduler yield here. */
        if (runtime_should_yield()) { x.r[15] = LOOP_ENTRY; regs_store(&x); return; }
        LoopStep st;
        Regs probe = x;
        loop_body(&probe, &st);            /* reads only: decide first */
        {
            Regs after = probe;
            loop_after_body(&after, &st);
            const int last = !((int32_t)after.r[8] < (int32_t)after.r[7]);
            const uint32_t cost = last ? kLoopExitCycles[st.path] : kLoopCycles[st.path];
            if (cost == 0u) {
                /* Not measured: the original runs this iteration and comes back
                 * through the dispatcher (or leaves the loop) by itself. */
                x.r[15] = LOOP_ENTRY;
                regs_store(&x);
                dosprom_arm9_main_afunc_02004108();
                return;
            }
        }
        x = probe;
        if (st.path == PATH_DRAWN) {
            for (int i = 0; i < 3; ++i) bus_write_u32(st.w_addr[i], st.w_val[i]);
            quad_apply(&x.r[4], LOOP_INC, x.r[13], &st.quad);
        }
        loop_after_body(&x, &st);
        const int more = (int32_t)x.r[8] < (int32_t)x.r[7];
        /* Commit at the next block boundary, then charge the iteration's cycles. */
        x.r[15] = more ? LOOP_ENTRY : LOOP_EXIT;
        regs_store(&x);
        set_flags_cmp(x.r[8], x.r[7]);     /* the quad's flags are overwritten by this cmp */
        x.cpsr = g_cpu.cpsr;
        runtime_tick(more ? kLoopCycles[st.path] : kLoopExitCycles[st.path]);
        if (runtime_unwinding()) return;
        if (!more) break;
    }
    /* Leave to 0x02004210 the way a recompiled fall-through does. */
    static NdsLinkSlot exit_slot = {0, 0u, LOOP_EXIT, 0};
    runtime_link_fallthrough(&exit_slot);
}

/* Verification: each dispatch at 0x02004108 is one iteration of the original
 * (its increment block branches back through the dispatcher). The expected
 * writes for that iteration are computed first, then the original runs. */
static LoopStep g_vl;
static int g_vl_next = -1, g_vl_total;
static uint32_t g_vl_expect_addr[21], g_vl_expect_val[21];
static unsigned long long g_vl_iters, g_vl_writes, g_vl_bad, g_vl_incomplete, g_vl_entry;
static int g_vl_prev_path = -1, g_vl_exit_path = -1;
static Measure g_vl_cycles[PATH_COUNT] = {
    {"loop 02004108 path neg"}, {"loop 02004108 path past-width"},
    {"loop 02004108 path empty"}, {"loop 02004108 path drawn"}};
static Measure g_vl_exit_cycles[PATH_COUNT] = {
    {"loop exit path neg"}, {"loop exit path past-width"},
    {"loop exit path empty"}, {"loop exit path drawn"}};

static void loop_verify_trace(uint32_t addr, uint32_t val) {
    if (g_vl_next < 0 || g_vl_next >= g_vl_total || g_nds_active != NDS_ARM9) return;
    const uint32_t pc = g_cpu.R[15];
    const int in_loop = pc >= LOOP_ENTRY && pc < LOOP_INC;
    const int in_quad = pc >= 0x02004280u && pc < 0x020043FCu;
    if (!in_loop && !in_quad) return;
    if (addr != g_vl_expect_addr[g_vl_next] || val != g_vl_expect_val[g_vl_next]) {
        if (g_vl_bad < 10)
            fprintf(stderr, "[dos-native] MISMATCH loop iter %llu write %d: original %08x=%08x, native %08x=%08x\n",
                    g_vl_iters, g_vl_next, (unsigned)addr, (unsigned)val,
                    (unsigned)g_vl_expect_addr[g_vl_next], (unsigned)g_vl_expect_val[g_vl_next]);
        g_vl_bad++;
    }
    g_vl_writes++;
    g_vl_next++;
}

static void loop_verify_iteration(void) {
    /* Cycle cost of the previous iteration: head to this head. */
    if (g_vl_prev_path >= 0) measure_note(&g_vl_cycles[g_vl_prev_path], g_runtime_cycles - g_vl_entry);
    if (g_vl_next >= 0 && g_vl_next != g_vl_total) g_vl_incomplete++;
    Regs x;
    regs_load(&x);
    loop_body(&x, &g_vl);
    g_vl_total = 0;
    if (g_vl.path == PATH_DRAWN) {
        for (int i = 0; i < 3; ++i) { g_vl_expect_addr[i] = g_vl.w_addr[i]; g_vl_expect_val[i] = g_vl.w_val[i]; }
        for (int i = 0; i < 18; ++i) { g_vl_expect_addr[3 + i] = g_vl.quad.addr[i]; g_vl_expect_val[3 + i] = g_vl.quad.val[i]; }
        g_vl_total = 21;
    }
    /* Will the original come back to the head? Same condition as the native loop. */
    loop_after_body(&x, &g_vl);
    const int loops = (int32_t)x.r[8] < (int32_t)x.r[7];
    g_vl_prev_path = loops ? g_vl.path : -1;
    g_vl_exit_path = loops ? -1 : g_vl.path;
    g_vl_next = 0;
    g_vl_entry = g_runtime_cycles;
    g_dos_bus_write_trace = loop_verify_trace;
    if ((++g_vl_iters & 0xFFFFu) == 0) {
        fprintf(stderr, "[dos-native] verify loop 02004108: iterations=%llu writes=%llu mismatches=%llu incomplete=%llu\n",
                g_vl_iters, g_vl_writes, g_vl_bad, g_vl_incomplete);
        for (int p = 0; p < PATH_COUNT; ++p) measure_print(&g_vl_cycles[p]);
        for (int p = 0; p < PATH_COUNT; ++p) measure_print(&g_vl_exit_cycles[p]);
    }
    dosprom_arm9_main_afunc_02004108();
}

void dosnative_arm9_loop_02004108(void) {
    static int announced;
    if (!announced) { announced = 1; announce("loop_02004108"); }
    if (g_cpu.R[15] != LOOP_ENTRY || !native_enabled()) {
        dosprom_arm9_main_afunc_02004108();
        return;
    }
    if (verify_target() == LOOP_ENTRY) { loop_verify_iteration(); return; }
    if (kLoopCycles[PATH_DRAWN] == 0u) { dosprom_arm9_main_afunc_02004108(); return; }
    loop_native();
}

/* 0x02004210: the loop's exit block. Always runs the original; in loop verify
 * mode it also records the last iteration's cost (loop head -> here). */
void dosnative_arm9_exit_02004210(void) {
    if (g_vl_exit_path >= 0 && g_cpu.R[15] == LOOP_EXIT) {
        measure_note(&g_vl_exit_cycles[g_vl_exit_path], g_runtime_cycles - g_vl_entry);
        g_vl_exit_path = -1;
    }
    dosprom_arm9_main_afunc_02004210();
}
