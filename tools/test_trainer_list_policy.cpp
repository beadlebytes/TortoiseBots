#include "../ai/playerbot/policy/gear/TrainerListPolicy.h"

#include <cstdlib>
#include <iostream>
#include <set>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using namespace ai::TrainerLists;

int main()
{
    // Every spell id has a share of its own, and none is 0 (a spell that would not show).
    std::set<std::uint64_t> shares;
    for (std::uint32_t id = 1; id <= 60000; ++id)
    {
        CHECK(SpellShare(id) != 0);
        CHECK(shares.insert(SpellShare(id)).second);
    }

    // One lost, one learned: the number of spells stays, the sum does not. Neither for two
    // swaps whose ids add up to the same.
    CHECK(SpellShare(100) + SpellShare(200) != SpellShare(100) + SpellShare(201));
    CHECK(SpellShare(100) + SpellShare(200) != SpellShare(101) + SpellShare(199));

    // In the first hour the 50th, 100th, ... kept list is compared, all are counted.
    Stats stats;
    int picked = 0;
    for (int i = 1; i <= 200; ++i)
    {
        bool const compare = KeptAndCompare(stats, 3599);
        CHECK(compare == (i % 50 == 0));
        picked += compare;
    }
    CHECK(picked == 4);

    // After it none, and the count of kept lists goes on.
    for (int i = 0; i < 100; ++i)
        CHECK(!KeptAndCompare(stats, 3600));

    Made(stats);
    Compared(stats, true);
    Compared(stats, true);
    Compared(stats, false);
    CHECK(TakeLine(stats, 300) == "trainer lists (300 s): kept 300, made anew 1, compared 3, different 1");
    CHECK(TakeLine(stats, 300) == "trainer lists (300 s): kept 0, made anew 0, compared 0, different 0");

    std::cout << "trainer list policy OK\n";
    return 0;
}
