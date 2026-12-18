// Tests for runtime/MeleeFlankProbe.h (TEMPORARY: remove with the probe once 2 rounds show the share).
//
// Build: cl /EHsc /std:c++17 tools/test_melee_flank_probe.cpp

#include "../runtime/MeleeFlankProbe.h"

#include <cstdio>
#include <cstdlib>
#include <vector>

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

using namespace TortoiseBots::MeleeFlankProbe;

static void TestArc()
{
    // A target at the origin facing +x (orientation 0).
    CHECK(Arc(0, 0, 0, 3, 0) == ArcKind::Front);
    CHECK(Arc(0, 0, 0, 3, 2) == ArcKind::Front);   // ~34 degrees
    CHECK(Arc(0, 0, 0, 1, 3) == ArcKind::Side);    // ~72 degrees
    CHECK(Arc(0, 0, 0, 0.1f, -3) == ArcKind::Side);
    CHECK(Arc(0, 0, 0, -1, 3) == ArcKind::Rear);   // ~108 degrees
    CHECK(Arc(0, 0, 0, -3, 0) == ArcKind::Rear);
    // Facing wraps: a target facing ~350 degrees, attacker at ~10 degrees, is in front.
    CHECK(Arc(0, 0, 6.11f, 3, 0.5f) == ArcKind::Front);
    // A target facing -y (orientation 3pi/2), attacker on +y: behind.
    CHECK(Arc(10, 10, 4.712f, 10, 13) == ArcKind::Rear);
}

static void PushU32(std::vector<std::uint8_t>& v, std::uint32_t x)
{
    for (int i = 0; i < 4; ++i)
        v.push_back(static_cast<std::uint8_t>(x >> (i * 8)));
}

static void PushPacked(std::vector<std::uint8_t>& v, std::uint64_t g)
{
    std::uint8_t mask = 0;
    std::vector<std::uint8_t> bytes;
    for (int i = 0; i < 8; ++i)
        if (std::uint8_t const b = static_cast<std::uint8_t>(g >> (i * 8)))
        {
            mask |= static_cast<std::uint8_t>(1u << i);
            bytes.push_back(b);
        }
    v.push_back(mask);
    v.insert(v.end(), bytes.begin(), bytes.end());
}

static std::vector<std::uint8_t> Packet(std::uint64_t attacker, std::uint64_t target, std::uint8_t subs,
    std::uint32_t state, std::uint32_t blocked)
{
    std::vector<std::uint8_t> v;
    PushU32(v, 0x22);
    PushPacked(v, attacker);
    PushPacked(v, target);
    PushU32(v, 120);
    v.push_back(subs);
    for (std::uint8_t i = 0; i < subs; ++i)
        for (int j = 0; j < 5; ++j)
            PushU32(v, 7);
    PushU32(v, state);
    PushU32(v, 0);
    PushU32(v, 0);
    PushU32(v, blocked);
    return v;
}

static void TestParse()
{
    std::uint64_t const bot = 0x0000000000004d2ull;          // a player guid
    std::uint64_t const mob = 0xF130000256000F1Aull;         // a creature guid
    AttackState s;
    std::vector<std::uint8_t> p = Packet(bot, mob, 1, kVictimParry, 0);
    CHECK(ParseAttackState(p.data(), p.size(), s));
    CHECK(s.attacker == bot && s.target == mob && s.targetState == kVictimParry && s.blocked == 0);
    p = Packet(mob, bot, 2, 1, 37);
    CHECK(ParseAttackState(p.data(), p.size(), s));
    CHECK(s.attacker == mob && s.target == bot && s.targetState == 1 && s.blocked == 37);
    // Cut short anywhere: refused, never read past the end.
    std::vector<std::uint8_t> const full = Packet(bot, mob, 1, 1, 0);
    for (std::size_t n = 0; n < full.size(); ++n)
        CHECK(!ParseAttackState(full.data(), n, s));
}

static void TestCounters()
{
    Counters c;
    c.AddArc(4, SwingFront, ArcKind::Rear);
    c.AddArc(4, SwingFront, ArcKind::Rear);
    c.AddArc(4, SwingFront, ArcKind::Front);
    c.Add(4, SwingParried);
    c.AddArc(4, AbilityFront, ArcKind::Side);
    c.Add(4, BehindCastOk, 3);
    c.Add(1, TankHitsTaken, 10);
    c.Add(1, TankParried, 2);
    c.Add(200, SwingFront); // a bad class id lands on 0
    auto rogue = c.Take(4);
    CHECK(rogue[SwingRear] == 2 && rogue[SwingFront] == 1 && rogue[AbilitySide] == 1 && rogue[BehindCastOk] == 3);
    std::string const line = Summary(rogue);
    CHECK(line.find("swings 3 (front 1, side 0, rear 2: rear 67%), parried 1 (33%)") == 0);
    CHECK(line.find("abilities 1 (front 0, side 1, rear 0: rear 0%)") != std::string::npos);
    CHECK(line.find("from-behind spells ok 3, refused not behind 0 (probe 0)") != std::string::npos);
    CHECK(c.Take(4)[SwingRear] == 0);    // taken and zeroed
    CHECK(Summary(c.Take(4)).empty());  // nothing counted: no line
    std::string const tank = Summary(c.Take(1));
    CHECK(tank.find("tank hits taken 10, parried 2 (20%)") != std::string::npos);
    CHECK(tank.find("swings 0 (front 0, side 0, rear 0: rear -)") == 0);
    CHECK(c.Take(0)[SwingFront] == 1);
}

static void TestMarks()
{
    Marks m;
    CHECK(m.Get(1234) == kNotMember);
    m.Set(1234, kMelee);
    m.Set(77, kTank);
    CHECK(m.Get(1234) == kMelee && m.Get(77) == kTank);
    m.Set(1234, kNotMember);
    CHECK(m.Get(1234) == kNotMember);
    m.Set(static_cast<std::uint32_t>(kMarkSlots), kMelee); // past the table: ignored
    CHECK(m.Get(static_cast<std::uint32_t>(kMarkSlots)) == kNotMember);
}

int main()
{
    TestArc();
    TestParse();
    TestCounters();
    TestMarks();
    std::printf("test_melee_flank_probe: %d checks passed\n", checks);
    return 0;
}
