// AiPlayerbot.FrozenBotLogSec: when a bot that cannot move counts as frozen, what explains it, and the five-minute line.
//   cl /EHsc /std:c++17 /I. tools\test_move_freeze.cpp
#include "../runtime/policy/movement/MoveFreezePolicy.h"

#include <cstdio>
#include <string>

static int fails = 0, checks = 0;
#define CHECK(c) do { ++checks; if (!(c)) { ++fails; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

using namespace ai::MoveFreeze;
constexpr std::uint32_t kLimit = 10000;

static bool Has(std::string const& line, char const* part) { return line.find(part) != std::string::npos; }

int main()
{
    // What explains a no.
    {
        Facts none;
        CHECK(KindOf(Block::Falling, none) == Kind::Real);
        CHECK(KindOf(Block::StunState, none) == Kind::Real); // the mark without a spell
        CHECK(KindOf(Block::ReturnHold, none) == Kind::Hold);
        Facts f;
        f.meal = true;
        CHECK(KindOf(Block::Falling, f) == Kind::Meal);
        f.boat = true;
        CHECK(KindOf(Block::Falling, f) == Kind::Boat);
        f.controlled = true;
        CHECK(KindOf(Block::StunState, f) == Kind::Spell);
        f.flying = true;
        CHECK(KindOf(Block::Taxi, f) == Kind::Flight);
        f.dead = true;
        CHECK(KindOf(Block::Dead, f) == Kind::Dead);
        CHECK(std::string(Name(Block::FrozenMark)) == "frozen-mark");
        CHECK(std::string(Name(Block::FlightMotion)) == "flight-motion");
        CHECK(std::string(Name(Block::Count)) == "?");
    }
    // One line a freeze, at the limit and not before.
    {
        Stats s;
        Watch w;
        CHECK(!w.Blocked(s, Block::Falling, Kind::Real, 1000, 0, kLimit));
        CHECK(!w.Blocked(s, Block::Falling, Kind::Real, 10999, 0, kLimit));
        CHECK(w.Blocked(s, Block::Falling, Kind::Real, 11000, 0, kLimit));
        CHECK(w.Ms(11000) == 10000);
        CHECK(!w.Blocked(s, Block::Falling, Kind::Real, 12000, 0, kLimit));
        CHECK(!w.Blocked(s, Block::Falling, Kind::Real, 40000, 0, kLimit));
        CHECK(s.waits == 1 && s.realTotal == 1 && s.kinds[0] == 1 && s.longestMs == 39000);
    }
    // A yes in between (PlayerbotAI::CanMoveFor closes the watch) and a long time without a wish to move start over.
    {
        Stats s;
        Watch w;
        w.Blocked(s, Block::Falling, Kind::Real, 1000, 0, kLimit);
        w.open = false;
        CHECK(!w.Blocked(s, Block::Falling, Kind::Real, 12000, 0, kLimit));
        CHECK(w.Ms(12000) == 0);
        CHECK(!w.Blocked(s, Block::Falling, Kind::Real, 12000 + kGapMs + 1, 0, kLimit));
        CHECK(w.Blocked(s, Block::Falling, Kind::Real, 12000 + 2 * kGapMs + 1, 0, kLimit)); // exactly the gap is still the same wait
        CHECK(s.waits == 3);
    }
    // Jump after jump without a yes for 59 s: one start line, kind=air, with the count, apart from the real ones.
    {
        Stats s;
        Watch w;
        int starts = 0;
        std::uint32_t moves = 7;
        for (std::uint32_t t = 1000; t <= 60000; t += 1000)
        {
            starts += w.Blocked(s, t % 2000 ? Block::Jumping : Block::Falling, Kind::Real, t, moves, kLimit);
            if (starts == 1 && t == 11000)
                CHECK(w.kind == Kind::Air && w.jumps == 6);
            if (t % 2000 == 0)
                ++moves;
        }
        CHECK(starts == 1 && w.jumps == 30 && s.waits == 1);
        CHECK(Names<Kind>(w.Kinds()) == "air" && w.RealMs(60000) == 0);
        CHECK(s.realTotal == 0 && s.longestMs == 0 && s.kinds[static_cast<int>(Kind::Air)] == 1);
        CHECK(Has(TakeLine(s, 300, 10), "frozen=0 longest=0s air=1 explained"));
    }
    // The same with a yes between the jumps: none.
    {
        Stats s;
        Watch w;
        for (std::uint32_t t = 1000, moves = 1; t <= 60000; t += 1000)
        {
            CHECK(!w.Blocked(s, Block::Jumping, Kind::Real, t, moves, kLimit));
            if (t % 2000 == 0)
            {
                w = Watch(); // PlayerbotAI::EndMoveFreeze
                ++moves;
            }
        }
        CHECK(s.kinds[static_cast<int>(Kind::Air)] == 0 && s.realTotal == 0);
    }
    // One jump it hangs in is real; so are two jumps when something else said no as well.
    {
        Stats s;
        Watch hangs;
        CHECK(!hangs.Blocked(s, Block::Jumping, Kind::Real, 1000, 5, kLimit));
        CHECK(hangs.Blocked(s, Block::Falling, Kind::Real, 11000, 5, kLimit));
        CHECK(hangs.kind == Kind::Real && hangs.jumps == 1);
        // It stays what it was told as, whatever comes after.
        CHECK(!hangs.Blocked(s, Block::Jumping, Kind::Real, 30000, 9, kLimit));
        CHECK(hangs.kind == Kind::Real && hangs.jumps == 5 && hangs.RealMs(30000) == 29000);
        Watch mark;
        CHECK(!mark.Blocked(s, Block::StunState, Kind::Real, 1000, 5, kLimit));
        CHECK(mark.Blocked(s, Block::Jumping, Kind::Real, 11000, 7, kLimit));
        CHECK(mark.kind == Kind::Real && mark.jumps == 2);
    }
    // Two jumps, then it hangs in the last one: air at the limit, real since that jump once no other comes for the limit's time.
    {
        Stats s;
        Watch w;
        w.Blocked(s, Block::Jumping, Kind::Real, 1000, 1, kLimit);
        w.Blocked(s, Block::Jumping, Kind::Real, 5000, 2, kLimit);
        CHECK(w.Blocked(s, Block::Falling, Kind::Real, 11000, 2, kLimit));
        CHECK(w.kind == Kind::Air && s.realTotal == 0);
        CHECK(!w.Blocked(s, Block::Falling, Kind::Real, 14999, 2, kLimit));
        CHECK(w.kind == Kind::Air);
        CHECK(!w.Blocked(s, Block::Falling, Kind::Real, 15000, 2, kLimit));
        CHECK(w.kind == Kind::Real && s.realTotal == 1);
        CHECK(!w.Blocked(s, Block::Falling, Kind::Real, 245000, 2, kLimit));
        CHECK(w.RealMs(245000) == 240000 && w.jumps == 2 && s.realTotal == 1 && s.waits == 1);
        CHECK(Names<Kind>(w.Kinds()) == "real+air");
    }
    // Air, then another test says no: real since then, counted when it lasts.
    {
        Stats s;
        Watch w;
        w.Blocked(s, Block::Jumping, Kind::Real, 1000, 1, kLimit);
        w.Blocked(s, Block::Jumping, Kind::Real, 9000, 2, kLimit);
        CHECK(w.Blocked(s, Block::Jumping, Kind::Real, 11000, 2, kLimit));
        CHECK(!w.Blocked(s, Block::StunState, Kind::Real, 12000, 2, kLimit));
        CHECK(w.kind == Kind::Real && s.realTotal == 0);
        CHECK(!w.Blocked(s, Block::Jumping, Kind::Real, 22000, 5, kLimit));
        CHECK(w.kind == Kind::Real && s.realTotal == 1 && w.RealMs(22000) == 10000 && w.jumps == 5);
    }
    // Rooted for 11 s, then dead for 5 minutes: nothing of it real.
    {
        Stats s;
        Watch w;
        w.Blocked(s, Block::Roots, Kind::Spell, 1000, 0, kLimit);
        CHECK(w.Blocked(s, Block::Roots, Kind::Spell, 12000, 0, kLimit));
        w.Blocked(s, Block::Dead, Kind::Dead, 12500, 0, kLimit);
        w.Blocked(s, Block::Dead, Kind::Dead, 312000, 0, kLimit);
        CHECK(w.Ms(312000) == 311000 && w.RealMs(312000) == 0 && s.realTotal == 0);
        CHECK(Names<Kind>(w.Kinds()) == "dead+spell");
    }
    // Dead, eating, on a boat, in flight: counted, never a line. When that ends and the bot still cannot move, that is a new wait.
    for (Kind quiet : { Kind::Dead, Kind::Meal, Kind::Boat, Kind::Flight })
    {
        Stats s;
        Watch w;
        CHECK(!w.Blocked(s, Block::Falling, quiet, 1000, 0, kLimit));
        CHECK(!w.Blocked(s, Block::Falling, quiet, 15000, 0, kLimit));
        CHECK(!w.told && s.kinds[static_cast<int>(quiet)] == 1 && s.realTotal == 0 && s.longestMs == 0);
        CHECK(!w.Blocked(s, Block::Falling, Kind::Real, 16000, 0, kLimit));
        CHECK(w.Blocked(s, Block::Falling, Kind::Real, 26000, 0, kLimit));
        CHECK(w.Ms(26000) == 10000);
    }
    // Held on purpose: 15 s gives a start and an end with the right reason, 5 s gives none.
    {
        Stats s;
        Watch w;
        int starts = 0;
        for (std::uint32_t t = 1000; t <= 16000; t += 500)
            starts += w.Blocked(s, Block::ReturnHold, Kind::Hold, t, 0, kLimit);
        CHECK(starts == 1 && w.told && w.Ms(16000) == 15000);
        CHECK(Names<Block>(w.blocks) == "return-hold" && Names<Kind>(w.Kinds()) == "hold");
        CHECK(s.realTotal == 0 && s.kinds[static_cast<int>(Kind::Hold)] == 1);
        Watch brief;
        for (std::uint32_t t = 1000; t <= 6000; t += 500)
            CHECK(!brief.Blocked(s, Block::ReturnHold, Kind::Hold, t, 0, kLimit));
        CHECK(!brief.told);
    }
    // Another reason during a freeze: no second start line, both in the end line. The real part counts once it lasts by itself.
    {
        Stats s;
        Watch w;
        w.Blocked(s, Block::StunState, Kind::Spell, 1000, 0, kLimit);
        CHECK(w.Blocked(s, Block::StunState, Kind::Spell, 11000, 0, kLimit));
        CHECK(!w.Blocked(s, Block::Falling, Kind::Real, 12000, 0, kLimit));
        CHECK(s.realTotal == 0);
        CHECK(!w.Blocked(s, Block::Falling, Kind::Real, 80000, 0, kLimit)); // no gap rule once the start line is out
        CHECK(s.realTotal == 1 && s.longestMs == 68000 && s.waits == 1);
        CHECK(!w.Blocked(s, Block::Roots, Kind::Spell, 81000, 0, kLimit));
        CHECK(!w.Blocked(s, Block::Falling, Kind::Real, 95000, 0, kLimit));
        CHECK(!w.Blocked(s, Block::Falling, Kind::Real, 106000, 0, kLimit));
        CHECK(s.realTotal == 1 && s.kinds[static_cast<int>(Kind::Spell)] == 1);
        CHECK(w.Ms(106000) == 105000);
        CHECK(w.RealMs(106000) == 69000 + 11000);
        CHECK(Names<Block>(w.blocks) == "roots+stun-state+falling" && Names<Kind>(w.Kinds()) == "real+spell");
        CHECK(Names<Block>(0) == "-");
    }
    // Held by a spell: from 60 s on once a stretch in longspell=, never in frozen=. The end does not count again.
    {
        Stats s;
        Watch w;
        for (std::uint32_t t = 1000; t < 61000; t += 1000)
            w.Blocked(s, Block::Roots, Kind::Spell, t, 0, kLimit);
        CHECK(s.longSpells == 0 && s.kinds[static_cast<int>(Kind::Spell)] == 1);
        for (std::uint32_t t = 61000; t <= 301000; t += 1000)
            w.Blocked(s, Block::Roots, Kind::Spell, t, 0, kLimit);
        CHECK(s.longSpells == 1 && s.realTotal == 0);
        CHECK(Has(TakeLine(s, 300, 10), "frozen=0 longest=0s air=0 explained: dead=0 spell=1 longspell=1 meal=0"));
        CHECK(Has(TakeLine(s, 300, 10), "spell=0 longspell=0"));
        // Something else for 1 s, then a second long root in the same wait; 70 s without a spell are not a long spell.
        w.Blocked(s, Block::Falling, Kind::Real, 302000, 0, kLimit);
        w.Blocked(s, Block::Roots, Kind::Spell, 303000, 0, kLimit);
        w.Blocked(s, Block::Roots, Kind::Spell, 363000, 0, kLimit);
        CHECK(s.longSpells == 1);
        w.Blocked(s, Block::Falling, Kind::Real, 364000, 0, kLimit);
        w.Blocked(s, Block::Falling, Kind::Real, 434000, 0, kLimit);
        CHECK(s.longSpells == 1 && s.realTotal == 1);
        // A limit above 60 s does not hide it.
        Stats s2;
        Watch w2;
        for (std::uint32_t t = 1000; t <= 71000; t += 10000)
            CHECK(!w2.Blocked(s2, Block::Roots, Kind::Spell, t, 0, 600000));
        CHECK(s2.longSpells == 1 && s2.kinds[static_cast<int>(Kind::Spell)] == 0);
    }
    // The clock's wrap.
    {
        Stats s;
        Watch w;
        CHECK(!w.Blocked(s, Block::Falling, Kind::Real, 0xFFFFFFFFu - 4999u, 0, kLimit));
        CHECK(w.Blocked(s, Block::Falling, Kind::Real, 5000, 0, kLimit));
    }
    // The line: also with all 0; the window starts over, the total stays.
    {
        Stats s;
        CHECK(Has(TakeLine(s, 0, 10), "frozen=0 hours=0.00 perhour=0.0"));
        Watch w;
        w.Blocked(s, Block::Falling, Kind::Real, 1000, 0, kLimit);
        w.Blocked(s, Block::Falling, Kind::Real, 14000, 0, kLimit);
        std::string const first = TakeLine(s, 1800, 10);
        CHECK(Has(first, "frozen bots sec=1800 limit=10 waits=1 frozen=1 longest=13s air=0 explained: dead=0"));
        CHECK(Has(first, "frozen=1 hours=0.50 perhour=2.0"));
        std::string const second = TakeLine(s, 1800, 10);
        CHECK(Has(second, "waits=0 frozen=0 longest=0s"));
        CHECK(Has(second, "frozen=1 hours=1.00 perhour=1.0"));
    }
    CHECK(ClampSec(0) == 0 && ClampSec(10) == 10 && ClampSec(9999) == 600);
    std::printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
