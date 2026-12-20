// Checks nds_fast_div::udiv/umod against real division (build for armhf, run
// under qemu-arm: that is where the reciprocal path is used).
#include <cstdint>
#include <cstdio>
#include "fast_div.h"

static uint64_t rng = 0x9E3779B97F4A7C15ull;
static uint64_t next() { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return rng; }

template <uint64_t D> static unsigned long long check(int n) {
    unsigned long long bad = 0;
    for (int i = 0; i < n; ++i) {
        uint64_t x;
        switch (i % 4) {
            case 0: x = next() >> 1; break;                    // anything < 2^63
            case 1: x = next() >> (1 + next() % 62); break;    // all magnitudes
            case 2: x = (next() >> 20) * D + (next() % 3) - 1; break;  // around multiples
            default: x = static_cast<uint64_t>(i); break;      // small values
        }
        x &= 0x7FFFFFFFFFFFFFFFull;
        volatile uint64_t vd = D;  // force the real (library) division as reference
        if (nds_fast_div::udiv<D>(x) != x / vd || nds_fast_div::umod<D>(x) != x % vd) {
            if (bad < 5) std::printf("  D=%llu x=%llu fast=%llu ref=%llu\n",
                (unsigned long long)D, (unsigned long long)x,
                (unsigned long long)nds_fast_div::udiv<D>(x), (unsigned long long)(x / vd));
            ++bad;
        }
    }
    std::printf("D=%-9llu %d values, %llu mismatches\n", (unsigned long long)D, n, bad);
    return bad;
}

int main() {
    const int n = 2000000;
    unsigned long long bad = check<2130>(n) + check<263>(n) + check<560190>(n) + check<33513982>(n);
    std::printf("%s (pointer size %u bytes)\n", bad ? "FAIL" : "PASS", (unsigned)sizeof(void*));
    return bad ? 1 : 0;
}
