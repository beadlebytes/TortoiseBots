// AiPlayerbot.CutCastEndsWait (ai/playerbot/policy/combat/CutCastWaitPolicy.h).
#include "../ai/playerbot/policy/combat/CutCastWaitPolicy.h"

#include <cstdio>

static int checks = 0, fails = 0;
#define CHECK(c) do { ++checks; if (!(c)) { ++fails; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main()
{
    namespace CW = ai::CutCastWait;
    CHECK(CW::Mode().load() == 0);
    CHECK(CW::ClampMode(0) == 0 && CW::ClampMode(1) == 1 && CW::ClampMode(3) == 3 && CW::ClampMode(9) == 3);
    for (std::uint32_t id = 1; id < 13; ++id)
        CHECK(!CW::AppliesTo(0, id) && CW::AppliesTo(1, id) && CW::AppliesTo(2, id) == (id % 4 < 2) && CW::AppliesTo(3, id) != CW::AppliesTo(2, id));

    std::uint32_t gcd = 9;
    {
        CW::Note n; // nothing begun
        n.Cut(0, 2000);
        CHECK(!n.IsCut() && !n.Take(2000, false, gcd) && gcd == 0);
    }
    {
        CW::Note n;
        n.Begin(585, 1234);
        CHECK(!n.Take(2000, false, gcd)); // not cut
        n.Begin(585, 1234);
        n.Cut(75, 2000); // another spell's message
        CHECK(!n.IsCut());
        n.Cut(585, 2000);
        CHECK(n.IsCut() && n.Take(2000, false, gcd) && gcd == 1234);
        CHECK(!n.IsCut() && !n.Take(2000, false, gcd) && gcd == 0); // once
        n.Cut(585, 2000);
        CHECK(!n.IsCut()); // told twice
    }
    {
        CW::Note n;
        n.Begin(585, 0);
        n.Cut(585, 2000);
        CHECK(!n.Take(3000, false, gcd)); // a walk set a newer wait
        n.Begin(585, 1234);
        n.Cut(585, 2000);
        CHECK(!n.Take(2000, true, gcd) && gcd == 0); // a cast runs
        n.Begin(585, 1234);
        n.Forget(); // the bot took a turn, then the late message comes
        n.Cut(585, 2000);
        CHECK(!n.IsCut());
        n.Begin(585, 1234);
        n.Cut(585, 2000);
        n.Begin(589, 5678); // a new cast before the next update
        CHECK(!n.IsCut() && !n.Take(2000, false, gcd));
    }

    std::printf("test_cut_cast_wait: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
