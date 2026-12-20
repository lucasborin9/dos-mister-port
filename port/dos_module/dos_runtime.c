// dos-mister: what the DoS module needs from a runtime that it has no C library for.

// The ARM runtime's division by zero, which in libgcc calls raise(): a module imports nothing. The DS has no division
// fault, and nothing relies on the result, so it gives 0
int __aeabi_idiv0(int r) {
    (void)r;
    return 0;
}

long long __aeabi_ldiv0(long long r) {
    (void)r;
    return 0;
}
