// AiPlayerbot.KeepPartOverNoPath: which answer of a path step counts, and the five-minute line.
//   cl /EHsc /std:c++17 /I. tools\test_keep_part.cpp
#include "../ai/playerbot/policy/travel/KeepPartPolicy.h"

#include <cstdio>
#include <thread>

static int fails = 0, checks = 0;
#define CHECK(c) do { ++checks; if (!(c)) { ++fails; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

using namespace ai::KeepPart;
constexpr std::uint32_t kNoPath = 0x08, kShortcut = 0x02, kNotUsing = 0x10;

int main()
{
    CHECK(On().load() == 0);
    // The setting changes one case only: a part, then a walkable answer that is no mesh path.
    for (std::uint32_t first = 0; first < 0x100; ++first)
        for (std::uint32_t second = 0; second < 0x100; ++second)
            for (bool walkable : { false, true })
            {
                Stats s;
                bool const off = TakeSecond(s, false, first, second, walkable), on = TakeSecond(s, true, first, second, walkable);
                bool const the = walkable && first == kIncomplete && second != kNormal && second != kIncomplete;
                if (off != walkable || on != (walkable && !the) || s.second != 2 || s.noPath != (the ? 2u : 0u) || s.kept != (the ? 1u : 0u))
                    ++fails;
            }
    ++checks;
    Stats s;
    CHECK(!TakeSecond(s, true, kIncomplete, kNoPath, true));      // the part stays
    CHECK(TakeSecond(s, true, kNoPath, kNoPath, true));           // nothing to keep: as before
    CHECK(TakeSecond(s, true, kIncomplete, kIncomplete, true));   // another part: as before, also a shorter one
    CHECK(TakeSecond(s, true, kIncomplete, kNormal, true));       // stairs marked as steep
    CHECK(!TakeSecond(s, true, kIncomplete, kNormal | kNotUsing, true)); // a failed search in a no-movement area
    CHECK(!TakeSecond(s, true, kIncomplete, kShortcut, true));
    CHECK(!TakeSecond(s, true, kIncomplete, kNormal, false));     // a cliff
    CHECK(TakeSecond(s, false, kIncomplete, kNoPath, true));
    CHECK(TakeLine(s, 300, 1) == "second path searches (300 s, KeepPartOverNoPath 1): searches 8, no path after a part 4, part kept 3");
    CHECK(TakeLine(s, 301, 0) == "second path searches (301 s, KeepPartOverNoPath 0): searches 0, no path after a part 0, part kept 0");
    // Links of the travel graph keep the old rule, on their own thread, also when scopes nest.
    CHECK(!OnHere());
    On().store(1);
    CHECK(OnHere());
    {
        GraphLinkScope outer;
        { GraphLinkScope inner; CHECK(!OnHere()); }
        CHECK(!OnHere());
        bool other = false;
        std::thread([&] { other = OnHere(); }).join();
        CHECK(other);
    }
    CHECK(OnHere());
    std::printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "keep part: OK", checks, fails);
    return fails ? 1 : 0;
}
