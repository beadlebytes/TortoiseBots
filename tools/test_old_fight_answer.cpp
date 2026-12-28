// Standalone test for the count of bots held back by an old fight answer.
// Build: cl /std:c++17 /EHsc /I. tools/test_old_fight_answer.cpp
#include "../ai/playerbot/policy/travel/OldFightAnswerPolicy.h"

#include <iostream>

using namespace ai::OldFightAnswer;

static int s_checks = 0, s_failed = 0;
#define CHECK(x) do { ++s_checks; if (!(x)) { ++s_failed; std::cerr << "FAILED line " << __LINE__ << ": " #x "\n"; } } while (0)

int main()
{
    // Held for 9 s: one wait, nothing to ask.
    {
        Stats s;
        Watch w;
        CHECK(!w.Check(s, false, 1000));
        for (std::uint32_t t = 1000; t <= 10000; t += 1000)
            CHECK(!w.Check(s, true, t));
        CHECK(!w.Check(s, false, 11500));
        CHECK(s.held == 1 && s.over == 0 && s.longestMs == 9000);
    }
    // Held for 32 s, asked at 10, 20 and 30 s: yes, no, no.
    {
        Stats s;
        Watch w;
        int asks = 0;
        for (std::uint32_t t = 0; t <= 32000; t += 2000)
            if (w.Check(s, true, t))
            {
                ++asks;
                CHECK(w.Asked(s, asks == 1, asks * 10) == (asks == 2));
            }
        CHECK(asks == 3 && s.held == 1 && s.over == 1 && s.no == 1 && s.noTwice == 1 && s.oldestSec == 30);
        CHECK(w.HeldMs() == 32000);
    }
    // A no and then a yes again is not "twice"; two waits count apart, also over a gap without a question.
    {
        Stats s;
        Watch w;
        w.Check(s, true, 0);
        CHECK(w.Check(s, true, 10000) && w.Asked(s, false, 5));
        CHECK(w.Check(s, true, 20000) && !w.Asked(s, true, 0));
        CHECK(w.Check(s, true, 30000) && !w.Asked(s, false, 5));
        CHECK(s.no == 1 && s.noTwice == 0);
        CHECK(!w.Check(s, true, 30000 + kGapMs + 1));
        CHECK(s.held == 2 && s.over == 1 && w.HeldMs() == 0);
    }
    // The clock's wrap.
    {
        Stats s;
        Watch w;
        CHECK(!w.Check(s, true, 0xFFFFF000u));
        CHECK(!w.Check(s, true, 0x00000100u));
        CHECK(w.Check(s, true, 0x00002000u) && s.held == 1);
    }
    // The line, and that it clears the counters.
    {
        Stats s;
        s.held = 40;
        s.over = 9;
        s.no = 4;
        s.noTwice = 3;
        s.longestMs = 61500;
        s.oldestSec = 58;
        CHECK(TakeLine(s, 300) == "old fight answers (300 s): held 40, over 10 s 9, fresh no 4, no twice 3, longest 61 s, oldest wrong answer 58 s");
        CHECK(TakeLine(s, 301) == "old fight answers (301 s): held 0, over 10 s 0, fresh no 0, no twice 0, longest 0 s, oldest wrong answer 0 s");
    }

    std::cout << "test_old_fight_answer: " << (s_failed ? "FAILED" : std::to_string(s_checks) + " checks passed") << "\n";
    return s_failed ? 1 : 0;
}
