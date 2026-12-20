// Platform micro-benchmark: compare the MiSTer's Cortex-A9 with the PC for the
// kinds of work the emulator does. Prints ns per operation for each test.
// Build: x86 `clang++ -O2 microbench.cpp -o microbench`, armhf via the build container.
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <vector>

using Clock = std::chrono::steady_clock;
static volatile uint32_t g_sink;

template <class F>
static void run(const char* name, uint64_t iters, F&& body) {
    const auto t0 = Clock::now();
    const uint32_t r = body(iters);
    const auto t1 = Clock::now();
    g_sink = r;
    const double ns = std::chrono::duration<double, std::nano>(t1 - t0).count();
    std::printf("%-28s %10.2f ns/op  (%llu ops, %.0f ms)\n", name, ns / iters,
                static_cast<unsigned long long>(iters), ns / 1e6);
}

static uint32_t op_add(uint32_t a, uint32_t b) { return a + b; }
static uint32_t op_xor(uint32_t a, uint32_t b) { return a ^ b; }
static uint32_t op_ror(uint32_t a, uint32_t b) { return (a >> (b & 31)) | (a << ((32 - b) & 31)); }
static uint32_t op_sub(uint32_t a, uint32_t b) { return a - b; }

int main() {
    run("clock_gettime(MONOTONIC)", 200000, [](uint64_t n) {
        timespec ts{}; uint32_t acc = 0;
        for (uint64_t i = 0; i < n; ++i) { clock_gettime(CLOCK_MONOTONIC, &ts); acc += ts.tv_nsec; }
        return acc;
    });
    run("integer mix loop", 50000000, [](uint64_t n) {
        uint32_t x = 2463534242u, acc = 0;
        for (uint64_t i = 0; i < n; ++i) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; acc += x * 2654435761u; }
        return acc;
    });
    for (size_t kb : {16u, 256u, 4096u, 16384u}) {
        std::vector<uint32_t> table(kb * 1024 / 4);
        for (size_t i = 0; i < table.size(); ++i) table[i] = static_cast<uint32_t>(i * 2654435761u);
        char name[64];
        std::snprintf(name, sizeof name, "random read %zu KB", kb);
        run(name, 20000000, [&](uint64_t n) {
            uint32_t x = 1u, acc = 0; const uint32_t mask = static_cast<uint32_t>(table.size() - 1);
            for (uint64_t i = 0; i < n; ++i) { x = x * 1664525u + 1013904223u; acc += table[(x >> 8) & mask]; }
            return acc;
        });
    }
    {
        std::atomic<uint32_t> a{0};
        run("atomic fetch_add seq_cst", 20000000, [&](uint64_t n) {
            for (uint64_t i = 0; i < n; ++i) a.fetch_add(1, std::memory_order_seq_cst);
            return a.load();
        });
        run("atomic load acquire", 50000000, [&](uint64_t n) {
            uint32_t acc = 0;
            for (uint64_t i = 0; i < n; ++i) acc += a.load(std::memory_order_acquire);
            return acc;
        });
    }
    {
        uint32_t (*table[4])(uint32_t, uint32_t) = {op_add, op_xor, op_ror, op_sub};
        run("indirect call dispatch", 50000000, [&](uint64_t n) {
            uint32_t acc = 1, x = 7;
            for (uint64_t i = 0; i < n; ++i) { x = x * 1103515245u + 12345u; acc = table[(x >> 16) & 3](acc, x); }
            return acc;
        });
    }
    return 0;
}
