// dos-mister: NitroSDK-PC's host on the MiSTer (M2).
//
// The host's software frame (256 x 384, both screens, ABGR8888) goes to the MiSTer presenter
// (port/mister/mister_present.c: Pinedra GL, HDMI/CRT layouts, the MiSTer's controller as an SDL virtual gamepad),
// and its mixed sound to /dev/MrAudio through the same file. NitroSDK-PC's host calls these from video.c and sound.c
// when built with -DDOS_MISTER (patches/nitrosdk-pc-dos.patch). Turned on by DOS_MISTER_PINEDRA=1.
#include "../mister/mister_present.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <time.h>

#define DS_W 256
#define DS_H 192

// The DoS module's jump page (port/dos_module/dos_boot.c, docs/native-port-plan.md M4): just below ITCM, free in the
// DS's map and within one ARM or Thumb-2 branch of all of main RAM and ITCM, where the game's patched functions jump
// on to the module's C. Mapped before anything else, as the module has no system calls of its own.
#define DOS_JUMP_PAGE 0x01ff0000u
#define DOS_JUMP_PAGE_SIZE 0x8000u

__attribute__((constructor)) static void MapJumpPage(void) {
    void *want = (void *)(uintptr_t)DOS_JUMP_PAGE;
    void *got = mmap(want, DOS_JUMP_PAGE_SIZE, PROT_READ | PROT_WRITE | PROT_EXEC,
                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (got != want) {
        fprintf(stderr, "dos-mister: mapping the jump page at %p failed\n", want);
        if (got != MAP_FAILED) {
            munmap(got, DOS_JUMP_PAGE_SIZE);
        }
    }
}

// DOS_NSP_FAKE_DISPLAY=1: the host goes the way it goes on the MiSTer, with nothing shown, for tests under qemu
static bool Fake(void) {
    static int fake = -1;
    if (fake < 0) {
        fake = getenv("DOS_NSP_FAKE_DISPLAY") != NULL;
    }
    return fake != 0;
}

bool dos_nsp_mister_active(void) {
    return Fake() || dos_mister_present_active();
}

// ABGR8888 (bytes R, G, B, A) to the presenter's ARGB8888 (bytes B, G, R, A)
static void Swizzle(uint32_t *out, const uint32_t *in) {
    for (int i = 0; i < DS_W * DS_H; i++) {
        uint32_t p = in[i];
        out[i] = (p & 0xff00ff00u) | ((p & 0xffu) << 16) | ((p >> 16) & 0xffu);
    }
}

unsigned int pc_lcd_frame_count(void);

static double Seconds(struct timeval t) {
    return (double)t.tv_sec + (double)t.tv_usec / 1e6;
}

// Every 5 seconds: the DS frames that passed, those shown, and the process's CPU time on all threads
static void LogSpeed(const uint32_t *frame) {
    static double last, lastCpu;
    static unsigned int lastFrames, shown;
    struct timespec now;
    struct rusage use;
    clock_gettime(CLOCK_MONOTONIC, &now);
    double t = (double)now.tv_sec + (double)now.tv_nsec / 1e9;
    shown++;
    if (last != 0 && t - last < 5) {
        return;
    }
    getrusage(RUSAGE_SELF, &use);
    // How much of each screen isn't black, to tell a game that draws nothing from a picture that gets lost
    int lit[2] = {0, 0};
    for (int i = 0; i < DS_W * DS_H * 2; i++) {
        lit[i >= DS_W * DS_H] += (frame[i] & 0xffffffu) != 0;
    }
    double cpu = Seconds(use.ru_utime) + Seconds(use.ru_stime);
    unsigned int frames = pc_lcd_frame_count();
    if (last != 0) {
        fprintf(stderr, "[dos-speed] frame %u: %.1f DS frames/s, %.1f shown/s, %.1f ms CPU per shown frame, lit "
                        "%d%% %d%%\n", frames,
                (frames - lastFrames) / (t - last), shown / (t - last), (cpu - lastCpu) * 1000 / shown,
                lit[0] * 100 / (DS_W * DS_H), lit[1] * 100 / (DS_W * DS_H));
    }
    last = t;
    lastCpu = cpu;
    lastFrames = frames;
    shown = 0;
}

void dos_nsp_mister_present(const uint32_t *frame) {
    LogSpeed(frame);
    if (Fake()) {
        // The frame's sum says whether anything is drawn; the first frame takes as long as Pinedra's start does
        static unsigned int count;
        uint32_t sum = 0;
        for (int i = 0; i < DS_W * DS_H * 2; i++) {
            sum = sum * 31 + (frame[i] & 0xffffffu);
        }
        if (count % 60 == 0) {
            fprintf(stderr, "[fake] shown %u sum %08x\n", count, sum);
        }
        if (count++ == 0) {
            nanosleep(&(struct timespec){2, 0}, NULL);
        }
        return;
    }
    static uint32_t top[DS_W * DS_H], bottom[DS_W * DS_H];
    Swizzle(top, frame);
    Swizzle(bottom, frame + DS_W * DS_H);
    dos_mister_present(top, DS_W, bottom, DS_W);
}

bool dos_nsp_mister_audio_on(void) {
    return dos_mister_audio_active();
}

void dos_nsp_mister_audio(const int16_t *frames, int count) {
    dos_mister_audio_write(frames, (uint32_t)count);
}

// The presenter's hooks into the recomp's frontend, unused here: engine A's split layers (the host composes the
// whole screen itself) and the recomp's save timer
unsigned dos_gpu2d_front_index(void) {
    return 0;
}

void dos_io_save_tick(void) {
}

// The presenter's GL 3D layer (port/mister/mister_3d.c) stays off in M2: NitroSDK-PC's 3D engine renders into the
// frame in software. The GL renderer comes back through the host's own hook (NITROSDK_PC_RENDERER=gl) at M6.
bool dos_mister_3d_active(void) {
    return false;
}

void dos_mister_3d_draw(int slot, float x, float y, float w, float h, int windowH, float darken) {
    (void)slot;
    (void)x;
    (void)y;
    (void)w;
    (void)h;
    (void)windowH;
    (void)darken;
}

void dos_mister_3d_stats(unsigned long long *frames, unsigned long long *batches, unsigned long long *uploads) {
    *frames = *batches = *uploads = 0;
}
