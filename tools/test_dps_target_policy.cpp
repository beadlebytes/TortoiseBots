#include "../ai/playerbot/policy/combat/DpsTargetPolicy.h"

#include <cstdlib>
#include <iostream>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using ai::CasterTargetBucket;
using ai::GeneralTargetBucket;
using ai::MobRoleCompare;
using ai::MobRoleRank;

int main()
{
    std::cout << "Starting TortoiseBots dps-target bucket tests...\n";

    // DpsHealerCasterFirst: healer before caster before the rest; off, no order.
    CHECK(MobRoleRank(true, true) == 0 && MobRoleRank(false, true) == 1 && MobRoleRank(false, false) == 2);
    // H5 summonerFirst: healer 0, summoner 1, caster 2, rest 3; off, the old scale whatever the summoner says.
    CHECK(ai::MobRoleRankSummoner(true, true, true, true) == 0);
    CHECK(ai::MobRoleRankSummoner(false, true, true, true) == 1 && ai::MobRoleRankSummoner(false, true, false, true) == 1);
    CHECK(ai::MobRoleRankSummoner(false, false, true, true) == 2 && ai::MobRoleRankSummoner(false, false, false, true) == 3);
    CHECK(ai::MobRoleRankSummoner(false, true, true, false) == 1 && ai::MobRoleRankSummoner(false, true, false, false) == 2);
    CHECK(MobRoleCompare(true, ai::MobRoleRankSummoner(false, true, true, true),
        ai::MobRoleRankSummoner(false, false, true, true)) < 0); // the engineer before a plain caster
    CHECK(MobRoleCompare(true, 0, 1) < 0);
    CHECK(MobRoleCompare(true, 2, 1) > 0);
    CHECK(MobRoleCompare(true, 1, 1) == 0);
    CHECK(MobRoleCompare(false, 0, 2) == 0);

    // -------------------------------------------------------------
    // (1) Caster buckets: preferred window in range wins.
    // -------------------------------------------------------------
    {
        // 5-30 s in range beats everything.
        CHECK(CasterTargetBucket(10.0f, true) > CasterTargetBucket(2.0f, true));
        CHECK(CasterTargetBucket(10.0f, true) > CasterTargetBucket(60.0f, true));
        CHECK(CasterTargetBucket(10.0f, true) > CasterTargetBucket(10.0f, false));
        // Low/out-of-window in range still beats out-of-range preferred.
        CHECK(CasterTargetBucket(2.0f, true) > CasterTargetBucket(10.0f, false));
        CHECK(CasterTargetBucket(60.0f, true) > CasterTargetBucket(10.0f, false));
        // Window edges inclusive.
        CHECK(CasterTargetBucket(5.0f, true) == CasterTargetBucket(30.0f, true));
        CHECK(CasterTargetBucket(5.0f, true) > CasterTargetBucket(4.9f, true));
        CHECK(CasterTargetBucket(30.0f, true) > CasterTargetBucket(30.1f, true));
        std::cout << "  [PASS] caster prefers 5-30 s in range\n";
    }

    // -------------------------------------------------------------
    // (2) General buckets: range decides, lifetime orders within.
    // -------------------------------------------------------------
    {
        CHECK(GeneralTargetBucket(true) > GeneralTargetBucket(false));
        CHECK(GeneralTargetBucket(true) == GeneralTargetBucket(true));
        std::cout << "  [PASS] in-range beats out-of-range\n";
    }

    std::cout << "All dps-target bucket checks PASSED!\n";
    return 0;
}
