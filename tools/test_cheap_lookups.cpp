// Standalone test for the cheaper lookups in a crowd (ai/playerbot/policy/rpg/CheapLookupsPolicy.h,
// AiPlayerbot.CheapLookups and AiPlayerbot.RpgTargetsSkipPlayers).
// Covers: crafting (no recipe, no forge needed, right forge, wrong forge, npc, full bags; the same answer as going
// through every recipe for each target; facts asked once per pick; another bot's or an ended pick is never used);
// rpg targets (old and new agree for every kind of unit and every dice result, and the odds are the same); sampling;
// the log line prints every field also when 0.
//
// Build and run:
//   cl /std:c++17 /W4 /EHsc tools/test_cheap_lookups.cpp   (or g++ -std=c++17 -Wall -Wextra)
//   test_cheap_lookups

#include "../ai/playerbot/policy/rpg/CheapLookupsPolicy.h"

#include <cstdio>
#include <cstdlib>
#include <random>
#include <thread>

using namespace ai::cheaplookups;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

static bool Has(std::string const& line, char const* text) { return line.find(text) != std::string::npos; }

struct Bot
{
    std::vector<Recipe> recipes;
    std::vector<uint32_t> craftable; // spells it can and should craft
    int loads = 0;
    int asks = 0;

    bool Craftable(uint32_t spellId)
    {
        ++asks;
        return std::find(craftable.begin(), craftable.end(), spellId) != craftable.end();
    }

    // The old loop of RpgCraftTrigger: every recipe, for this one target.
    bool Old(uint32_t forge)
    {
        for (Recipe const& recipe : recipes)
        {
            if (recipe.focusId && recipe.focusId != forge)
                continue;
            if (Craftable(recipe.spellId))
                return true;
        }
        return false;
    }

    bool New(CraftPick& pick, uint32_t forge)
    {
        return pick.Answer(forge, [this] { ++loads; return recipes; },
            [this](uint32_t spellId) { return Craftable(spellId); });
    }
};

static void TestBags()
{
    CHECK(!BagsTooFullToCraft(80, false));
    CHECK(BagsTooFullToCraft(81, false));
    CHECK(!BagsTooFullToCraft(60, true));
    CHECK(BagsTooFullToCraft(61, true));
}

static void TestCraftCases()
{
    uint32_t const NPC = 0, ANVIL = 1, FIRE = 4;
    Mode() = MODE_ON;

    Bot none;
    { CraftPick pick(&none); CHECK(!none.New(pick, NPC)); CHECK(!none.New(pick, ANVIL)); }

    Bot bandage{{{100, 0}}, {100}};
    { CraftPick pick(&bandage); CHECK(bandage.New(pick, NPC)); CHECK(bandage.New(pick, ANVIL)); }

    Bot smith{{{200, ANVIL}}, {200}};
    { CraftPick pick(&smith); CHECK(smith.New(pick, ANVIL)); CHECK(!smith.New(pick, FIRE)); CHECK(!smith.New(pick, NPC)); }

    Bot noMaterials{{{100, 0}, {200, ANVIL}}, {}};
    { CraftPick pick(&noMaterials); CHECK(!noMaterials.New(pick, ANVIL)); CHECK(!noMaterials.New(pick, NPC)); }
}

static void TestFactsAskedOnce()
{
    Mode() = MODE_ON;
    Bot bot{{{1, 0}, {2, 1}, {3, 4}, {4, 9}}, {}};
    CraftPick pick(&bot);
    for (int target = 0; target < 50; ++target)
        CHECK(!bot.New(pick, target % 2)); // npcs and anvils
    CHECK(bot.loads == 1);
    CHECK(bot.asks == 2); // the recipe without a forge and the anvil one, once each; no fire or forge 9 in sight
}

static void TestCraftSameAsOld()
{
    Mode() = MODE_ON;
    std::mt19937 rng(1);
    int yes = 0;
    for (int round = 0; round < 2000; ++round)
    {
        Bot bot;
        for (uint32_t spell = 1, count = rng() % 8; spell <= count; ++spell)
        {
            bot.recipes.push_back({spell, rng() % 4});
            if (rng() % 4 == 0)
                bot.craftable.push_back(spell);
        }
        CraftPick pick(&bot);
        for (int target = 0; target < 10; ++target)
        {
            uint32_t const forge = rng() % 5;
            bool const old = bot.Old(forge);
            CHECK(bot.New(pick, forge) == old);
            yes += old;
        }
    }
    CHECK(yes > 2000 && yes < 18000); // both answers were seen
}

static void TestPickScope()
{
    int botA = 0, botB = 0;
    Mode() = MODE_OFF;
    CHECK(!CraftPick::For(&botA));
    { CraftPick pick(&botA); CHECK(!CraftPick::For(&botA)); } // setting 0: the old way
    Mode() = MODE_CHECK;
    CHECK(!CraftPick::For(&botA));
    {
        CraftPick pick(&botA);
        CHECK(CraftPick::For(&botA) == &pick);
        CHECK(!CraftPick::For(&botB));
        CHECK(pick.PickMode() == MODE_CHECK);
        {
            CraftPick inner(&botB);
            CHECK(CraftPick::For(&botB) == &inner);
            CHECK(!CraftPick::For(&botA));
        }
        CHECK(CraftPick::For(&botA) == &pick);
        CraftPick* elsewhere = &pick;
        std::thread([&] { elsewhere = CraftPick::For(&botA); }).join();
        CHECK(!elsewhere); // only the thread that runs the pick sees it
    }
    CHECK(!CraftPick::For(&botA));
}

struct FakeUnit
{
    bool entry, player, spirit, flag, hostile, friendly;
    mutable int dear = 0; // hostile and friendly checks made

    bool EntryMatches() const { return entry; }
    bool IsPlayer() const { return player; }
    bool IsSpiritHealer() const { return spirit; }
    bool HasRpgFlag() const { return flag; }
    bool IsHostile() const { ++dear; return hostile; }
    bool IsFriendly() const { ++dear; return friendly; }
};

static void TestRpgTargetsSameAsOld()
{
    for (int bits = 0; bits < 64; ++bits)
    {
        FakeUnit const unit{(bits & 1) != 0, (bits & 2) != 0, (bits & 4) != 0, (bits & 8) != 0, (bits & 16) != 0,
            (bits & 32) != 0};
        for (int dice = 0; dice < 4; ++dice)
        {
            auto const friendRoll = [dice] { return (dice & 1) != 0; };
            auto const anyRoll = [dice] { return (dice & 2) != 0; };
            CHECK(AcceptRpgTarget(unit, friendRoll, anyRoll) == AcceptRpgTargetOld(unit, friendRoll, anyRoll));
        }
        CHECK(RpgTargetOdds<false>(unit) == RpgTargetOdds<true>(unit));
    }

    auto const lose = [] { return false; };
    auto const win = [] { return true; };
    FakeUnit const vendor{false, false, false, true, false, true};
    CHECK(AcceptRpgTarget(vendor, lose, lose));
    CHECK(RpgTargetOdds<false>(vendor) == 7);
    FakeUnit const pet{false, false, false, false, false, true}; // no flag: only with luck
    CHECK(!AcceptRpgTarget(pet, lose, lose));
    CHECK(pet.dear == 0); // both dice lost: no hostile or friendly check
    CHECK(AcceptRpgTarget(pet, win, lose));
    CHECK(RpgTargetOdds<false>(pet) == 6);
    FakeUnit const neutral{false, false, false, false, false, false};
    CHECK(RpgTargetOdds<false>(neutral) == 4);
    FakeUnit const player{false, true, false, false, false, true};
    CHECK(RpgTargetOdds<false>(player) == 0);
    FakeUnit const playerEntryZero{true, true, false, false, true, false}; // today's entry 0 match, even hostile
    CHECK(RpgTargetOdds<false>(playerEntryZero) == 7);
}

static void TestRpgTargetOddsAreTheSame()
{
    FakeUnit const units[] = {{false, false, false, false, false, true}, {false, false, false, false, false, false}};
    double const expected[] = {0.24 + 0.76 * 0.04, 0.04}; // friendly, neutral
    std::mt19937 rng(7);
    std::uniform_int_distribution<int> percent(1, 100);
    auto const rollFriend = [&] { return percent(rng) < 25; };
    auto const rollAny = [&] { return percent(rng) < 5; };
    int const rolls = 200000;
    for (int i = 0; i < 2; ++i)
    {
        int now = 0, old = 0;
        for (int roll = 0; roll < rolls; ++roll)
        {
            now += AcceptRpgTarget(units[i], rollFriend, rollAny);
            old += AcceptRpgTargetOld(units[i], rollFriend, rollAny);
        }
        CHECK(now > (expected[i] - 0.005) * rolls && now < (expected[i] + 0.005) * rolls);
        CHECK(old > (expected[i] - 0.005) * rolls && old < (expected[i] + 0.005) * rolls);
    }
}

static void TestSampleAndLine()
{
    TakeLine();
    Lookup& craft = TheStats().craft;
    int sampled = 0;
    for (int i = 0; i < 100; ++i)
        sampled += craft.TakeSample(MODE_ON) || craft.TakeSample(MODE_OFF);
    CHECK(sampled == 0);
    for (int i = 0; i < 100; ++i)
        sampled += craft.TakeSample(MODE_CHECK);
    CHECK(sampled == 5);

    CHECK(!craft.Compared(true));
    for (uint64_t i = 0; i < DIFFER_LINES; ++i)
        CHECK(craft.Compared(false));
    CHECK(!craft.Compared(false)); // counted, no more lines this window

    craft.Count(true);
    craft.Count(false);
    TheStats().friendly.Count(true);
    TheStats().entryZero += 3;
    TheStats().playersLetIn += 40;
    Mode() = MODE_CHECK;
    SkipPlayers() = 1;
    std::string const line = TakeLine();
    CHECK(Has(line, "BOTPERF cheapLookups: mode=2 skipPlayers=1 craftChecks=2 craftYes=1 craftSampled=7 craftDiffer=6 "));
    CHECK(Has(line, " friendlyChecks=1 friendlyYes=1 friendlySampled=0 friendlyDiffer=0 "));
    CHECK(Has(line, " entryZero=3 playersLetIn=40"));

    Mode() = MODE_OFF;
    SkipPlayers() = 0;
    CHECK(TakeLine() == "BOTPERF cheapLookups: mode=0 skipPlayers=0"
        " craftChecks=0 craftYes=0 craftSampled=0 craftDiffer=0"
        " friendlyChecks=0 friendlyYes=0 friendlySampled=0 friendlyDiffer=0"
        " rpgTargetsChecks=0 rpgTargetsYes=0 rpgTargetsSampled=0 rpgTargetsDiffer=0 entryZero=0 playersLetIn=0");
}

int main()
{
    TestBags();
    TestCraftCases();
    TestFactsAskedOnce();
    TestCraftSameAsOld();
    TestPickScope();
    TestRpgTargetsSameAsOld();
    TestRpgTargetOddsAreTheSame();
    TestSampleAndLine();
    std::printf("test_cheap_lookups: %d checks passed\n", checks);
    return 0;
}
