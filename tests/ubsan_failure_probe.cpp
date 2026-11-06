#include <climits>

// Deliberate UB: the companion CTest must see a diagnostic AND a nonzero exit, even when
// UBSAN_OPTIONS asks the runtime to recover. This program never links into the SDK.
int main() {
    volatile int maximum = INT_MAX;
    volatile int overflow = maximum + 1;
    (void)overflow;
    return 0;
}