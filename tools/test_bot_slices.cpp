// Tests for runtime/BotSlices.h (AiPlayerbot.SettledBotSlices, AiPlayerbot.RandomBotSlices).
// Build: cl /EHsc /std:c++17 tools/test_bot_slices.cpp
#include "../runtime/BotSlices.h"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <random>

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

using namespace TortoiseBots;
using BotSlices::Slice;
using BotSlices::Turn;

int main()
{
    CHECK(BotSlices::Clean(0) == 0 && BotSlices::Clean(1) == 0 && BotSlices::Clean(2) == 2);
    CHECK(BotSlices::Clean(64) == 64 && BotSlices::Clean(65) == 64 && BotSlices::Clean(4000000000u) == 64);
    CHECK(Slice().Has(0) && Slice().Has(12345));

    // Off: every call has all bots, and no slice is due by time.
    {
        Turn turn;
        for (uint32_t i = 0; i < 20; ++i)
            CHECK(turn.Next(i % 2).Has(i));
        CHECK(turn.Due(5000, 1000, 0) == 0 && turn.Due(5000, 1000, 1) == 0);
    }

    // Bots come and go between any two slices: one that stays for the whole round is met exactly once.
    std::mt19937 rng(7);
    for (uint32_t slices : { 2u, 8u, 10u, 64u })
    {
        Turn turn;
        std::map<uint32_t, uint32_t> met; // guid -> visits this round; a bot that came during the round is not in it
        std::map<uint32_t, bool> here;
        for (uint32_t i = 0; i < 300; ++i)
            here[rng() % 9000] = true;
        for (int round = 0; round < 30; ++round)
        {
            met.clear();
            for (auto const& bot : here)
                met[bot.first] = 0;
            for (uint32_t s = 0; s < slices; ++s)
            {
                Slice const slice = turn.Next(slices);
                for (auto const& bot : here)
                    if (slice.Has(bot.first) && met.count(bot.first))
                        ++met[bot.first];
                uint32_t const gone = std::next(here.begin(), rng() % here.size())->first;
                here.erase(gone);
                met.erase(gone);
                uint32_t const comes = rng() % 9000;
                if (!here.count(comes))
                    here[comes] = true;
            }
            for (auto const& bot : met)
                CHECK(bot.second == 1);
        }
    }

    // By time: a round keeps its length whatever the updates take, and no update owes more than one round.
    for (uint32_t tick : { 1u, 20u, 52u, 100u, 130u, 999u })
    {
        Turn turn;
        uint64_t due = 0, time = 0;
        for (int i = 0; i < 20000; ++i)
        {
            uint32_t const n = turn.Due(tick, 1000, 10);
            CHECK(n <= 10);
            due += n;
            time += tick;
        }
        CHECK(due == time / 100);
    }
    {
        Turn turn;
        CHECK(turn.Due(60000, 1000, 10) == 10); // a long stall is not made up for
        CHECK(turn.Due(99, 1000, 10) == 0);
        CHECK(turn.Due(1, 1000, 10) == 1);
        CHECK(turn.Due(4000000000u, 4000000000u, 64) == 64);
        CHECK(turn.Due(0, 0, 8) == 0);
    }
    // Another number of slices begins a new round at its first one.
    {
        Turn turn;
        turn.Next(8);
        turn.Next(8);
        CHECK(turn.Next(10).index == 0 && turn.Next(10).index == 1 && turn.Next(0).of == 0 && turn.Next(8).index == 0);
    }

    BotSlices::Window().Visit(950);
    BotSlices::Window().Visit(1040);
    CHECK(BotSlices::TakeLine() == "BOTPERF slices settled=0 updates=0 looks=0 glances=0 hidden=0 randomBots=0 visits=2 "
        "gapMinMs=950 gapMaxMs=1040 sliceUsMax=0");
    CHECK(BotSlices::TakeLine().find("visits=0 gapMinMs=0 gapMaxMs=0") != std::string::npos);
    std::printf("test_bot_slices: %d checks passed\n", checks);
    return 0;
}
