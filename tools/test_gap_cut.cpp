// Standalone test for the long steps of a move's route (AiPlayerbot.GapCutMinLegYd).
// Build: cl /std:c++17 /EHsc /I. tools/test_gap_cut.cpp

#include "../ai/playerbot/policy/travel/GapCutPolicy.h"

#include <iostream>
#include <limits>

using namespace ai::GapCut;

static int s_checks = 0, s_failed = 0;
#define CHECK(c) do { ++s_checks; if (!(c)) { ++s_failed; std::cout << "FAILED line " << __LINE__ << ": " #c "\n"; } } while (0)

int main()
{
    CHECK(MinLegYd().load() == 0.0f);
    CHECK(ClampYd(0.0f) == 0.0f && ClampYd(-3.0f) == 0.0f && ClampYd(3.0f) == 3.0f && ClampYd(500.0f) == kMaxYd);
    CHECK(ClampYd(std::numeric_limits<float>::quiet_NaN()) == 0.0f);
    CHECK(ClampYd(std::numeric_limits<float>::infinity()) == kMaxYd);

    // At 0 every long step cuts, also right at the first point.
    CHECK(!GoesOver(0.0f, 0.0f) && !GoesOver(0.8f, 0.0f) && !GoesOver(50.0f, 0.0f));
    // At 3: Booty Bay's 0.8 yd goes on, 3 yd and more is cut.
    CHECK(GoesOver(0.8f, 3.0f) && GoesOver(2.9f, 3.0f) && !GoesOver(3.0f, 3.0f) && !GoesOver(16.0f, 3.0f));

    Stats s;
    CHECK(TakeLine(s, 300, 0.0f) == "moves at a long step of their route (300 s, GapCutMinLegYd 0.0): cut 0, of them under 3 yd long 0, gone over 0");
    Count(s, 0.8f, false);
    Count(s, 40.0f, false);
    Count(s, 3.0f, false);
    Count(s, 0.8f, true);
    Count(s, 12.0f, true);
    CHECK(TakeLine(s, 301, 3.0f) == "moves at a long step of their route (301 s, GapCutMinLegYd 3.0): cut 3, of them under 3 yd long 1, gone over 2");
    CHECK(TakeLine(s, 300, 3.0f) == "moves at a long step of their route (300 s, GapCutMinLegYd 3.0): cut 0, of them under 3 yd long 0, gone over 0");
    // The longest line fits.
    s.cut = s.cutShort = s.over = 4294967295u;
    CHECK(TakeLine(s, 4294967295u, kMaxYd).find("gone over 4294967295") != std::string::npos);

    std::cout << "test_gap_cut: " << (s_failed ? "FAILED" : std::to_string(s_checks) + " checks passed") << "\n";
    return s_failed ? 1 : 0;
}
