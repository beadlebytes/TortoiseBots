#include "../ai/playerbot/policy/loot/BlockerSightPolicy.h"

#include <cstdint>
#include <cstdlib>
#include <iostream>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using ai::BlockerSkipLogged;
using ai::kBlockerSightHeight;
using ai::kBlockerSkipLogEvery;
using ai::kBlockerSkipLogFirst;

int main()
{
    std::cout << "Starting TortoiseBots blocker-sight policy tests...\n";

    // The ray ends about at the chest of a bot standing at the object, not on the object's own point.
    CHECK(kBlockerSightHeight > 1.0f && kBlockerSightHeight <= 3.0f);
    std::cout << "  [PASS] sight height above the object\n";

    // Every skip of the first 50 is logged, so an acceptance run sees each one.
    CHECK(BlockerSkipLogged(0) == false);
    for (uint64_t n = 1; n <= kBlockerSkipLogFirst; ++n)
        CHECK(BlockerSkipLogged(n));
    std::cout << "  [PASS] first skips all logged\n";

    // After that, one line in every 100: a bot parked at a node with a mob behind a wall cannot flood the log.
    uint64_t logged = 0;
    for (uint64_t n = kBlockerSkipLogFirst + 1; n <= 10000; ++n)
        if (BlockerSkipLogged(n))
            ++logged;
    CHECK(logged == 10000 / kBlockerSkipLogEvery);
    CHECK(BlockerSkipLogged(kBlockerSkipLogFirst + 1) == false);
    CHECK(BlockerSkipLogged(100) && BlockerSkipLogged(200) && !BlockerSkipLogged(199));
    std::cout << "  [PASS] later skips sampled 1 in 100\n";

    std::cout << "All blocker-sight policy tests passed.\n";
    return 0;
}
