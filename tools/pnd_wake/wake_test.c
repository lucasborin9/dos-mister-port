/* Shows the hang of Pinedra SDK 0.5.83's driver with PND_WAKE_KB=16: frames of n 8-byte GL records each, 6 alike in a
 * row, the driver thread given time to fall asleep before each. "wake_test 511 511" hangs at the 3rd frame, whose
 * records and swap fill a 4096-byte batch exactly; without PND_WAKE_KB it does not (docs/native-port-plan.md, M6).
 * Link with the driver's libGL.so.1 and run with LD_LIBRARY_PATH at it, on the MiSTer with the SDK core loaded. */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <signal.h>
int pnd_gl_open(int, int); void pnd_gl_swap(void); void glLoadIdentity(void);
static volatile int n, k;
static void hung(int s) { char b[99]; int l = snprintf(b, 99, "HUNG: frame %d of a run of frames of %d records (%d bytes with the swap)\n", k, n, n * 8 + 8); write(1, b, l); _exit(3); }
int main(int c, char **v)
{
    if (!pnd_gl_open(640, 480)) return 1;
    signal(SIGALRM, hung);
    for (n = atoi(v[1]); n <= atoi(v[2]); n++)
        for (k = 1; k <= 6; k++) { alarm(4); usleep(3000); for (int i = 0; i < n; i++) glLoadIdentity(); pnd_gl_swap(); }
    printf("no hang, %s..%s records\n", v[1], v[2]);
    fflush(stdout); _exit(0);
}
