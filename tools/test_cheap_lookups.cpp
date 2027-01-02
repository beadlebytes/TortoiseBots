// Standalone test for the cheaper lookups in a crowd (ai/playerbot/policy/rpg/CheapLookupsPolicy.h,
// and AiPlayerbot.RpgTargetsSkipPlayers).
// Covers: crafting (no recipe, no forge needed, right forge, wrong forge, npc, full bags; the same answer as going
// through every recipe for each target; facts asked once per pick; another bot's or an ended pick is never used);
// rpg targets (the same answer as the plain rule for every kind of unit and every dice result, and the odds are the same);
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

    // The plain rule, as RpgCraftTrigger::CanCraftOutsidePick: every recipe, for this one target.
    bool Plain(uint32_t forge)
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

    bool InPick(TargetPick& pick, uint32_t forge)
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

    Bot none;
    { TargetPick pick(&none); CHECK(!none.InPick(pick, NPC)); CHECK(!none.InPick(pick, ANVIL)); }

    Bot bandage{{{100, 0}}, {100}};
    { TargetPick pick(&bandage); CHECK(bandage.InPick(pick, NPC)); CHECK(bandage.InPick(pick, ANVIL)); }

    Bot smith{{{200, ANVIL}}, {200}};
    { TargetPick pick(&smith); CHECK(smith.InPick(pick, ANVIL)); CHECK(!smith.InPick(pick, FIRE)); CHECK(!smith.InPick(pick, NPC)); }

    Bot noMaterials{{{100, 0}, {200, ANVIL}}, {}};
    { TargetPick pick(&noMaterials); CHECK(!noMaterials.InPick(pick, ANVIL)); CHECK(!noMaterials.InPick(pick, NPC)); }
}

static void TestFactsAskedOnce()
{
    Bot bot{{{1, 0}, {2, 1}, {3, 4}, {4, 9}}, {}};
    TargetPick pick(&bot);
    for (int target = 0; target < 50; ++target)
        CHECK(!bot.InPick(pick, target % 2)); // npcs and anvils
    CHECK(bot.loads == 1);
    CHECK(bot.asks == 2); // the recipe without a forge and the anvil one, once each; no fire or forge 9 in sight
}

static void TestCraftSameAsPlainRule()
{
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
        TargetPick pick(&bot);
        for (int target = 0; target < 10; ++target)
        {
            uint32_t const forge = rng() % 5;
            bool const plain = bot.Plain(forge);
            CHECK(bot.InPick(pick, forge) == plain);
            yes += plain;
        }
    }
    CHECK(yes > 2000 && yes < 18000); // both answers were seen
}

static void TestPickScope()
{
    int botA = 0, botB = 0;
    CHECK(!TargetPick::For(&botA));
    {
        TargetPick pick(&botA);
        CHECK(TargetPick::For(&botA) == &pick);
        CHECK(!TargetPick::For(&botB));
        {
            TargetPick inner(&botB);
            CHECK(TargetPick::For(&botB) == &inner);
            CHECK(!TargetPick::For(&botA));
        }
        CHECK(TargetPick::For(&botA) == &pick);
        TargetPick* elsewhere = &pick;
        std::thread([&] { elsewhere = TargetPick::For(&botA); }).join();
        CHECK(!elsewhere); // only the thread that runs the pick sees it
    }
    CHECK(!TargetPick::For(&botA));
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

// The plain rule AcceptRpgTarget must match: friend or foe is asked for every unit, and the dice come last.
template<class RollFriend, class RollAny>
static bool PlainRule(FakeUnit const& unit, RollFriend const& rollFriend, RollAny const& rollAny)
{
    if (unit.EntryMatches())
        return true;
    if (unit.IsHostile() || unit.IsPlayer() || unit.IsSpiritHealer())
        return false;
    if (unit.HasRpgFlag())
        return true;
    return (rollFriend() && unit.IsFriendly()) || rollAny();
}

// The answer without chance: bit 0 = yes if both dice lose, bit 1 = if only the first wins, bit 2 = if only the second wins.
static int Odds(FakeUnit const& unit)
{
    auto const lose = [] { return false; };
    auto const win = [] { return true; };
    return (AcceptRpgTarget(unit, lose, lose) ? 1 : 0) | (AcceptRpgTarget(unit, win, lose) ? 2 : 0) |
        (AcceptRpgTarget(unit, lose, win) ? 4 : 0);
}

static void TestRpgTargetsSameAsPlainRule()
{
    for (int bits = 0; bits < 64; ++bits)
    {
        FakeUnit const unit{(bits & 1) != 0, (bits & 2) != 0, (bits & 4) != 0, (bits & 8) != 0, (bits & 16) != 0,
            (bits & 32) != 0};
        for (int dice = 0; dice < 4; ++dice)
        {
            auto const friendRoll = [dice] { return (dice & 1) != 0; };
            auto const anyRoll = [dice] { return (dice & 2) != 0; };
            CHECK(AcceptRpgTarget(unit, friendRoll, anyRoll) == PlainRule(unit, friendRoll, anyRoll));
        }
    }

    auto const lose = [] { return false; };
    auto const win = [] { return true; };
    FakeUnit const vendor{false, false, false, true, false, true};
    CHECK(AcceptRpgTarget(vendor, lose, lose));
    CHECK(Odds(vendor) == 7);
    FakeUnit const pet{false, false, false, false, false, true}; // no flag: only with luck
    CHECK(!AcceptRpgTarget(pet, lose, lose));
    CHECK(pet.dear == 0); // both dice lost: no hostile or friendly check
    CHECK(AcceptRpgTarget(pet, win, lose));
    CHECK(Odds(pet) == 6);
    FakeUnit const neutral{false, false, false, false, false, false};
    CHECK(Odds(neutral) == 4);
    FakeUnit const player{false, true, false, false, false, true};
    CHECK(Odds(player) == 0);
    FakeUnit const playerEntryZero{true, true, false, false, true, false}; // the entry 0 match, even hostile
    CHECK(Odds(playerEntryZero) == 7);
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
        int now = 0, plain = 0;
        for (int roll = 0; roll < rolls; ++roll)
        {
            now += AcceptRpgTarget(units[i], rollFriend, rollAny);
            plain += PlainRule(units[i], rollFriend, rollAny);
        }
        CHECK(now > (expected[i] - 0.005) * rolls && now < (expected[i] + 0.005) * rolls);
        CHECK(plain > (expected[i] - 0.005) * rolls && plain < (expected[i] + 0.005) * rolls);
    }
}

static void TestPickFacts()
{
    int bot = 0, loads = 0;
    TargetPick pick(&bot);
    auto const items = [&] { ++loads; return std::vector<uint32_t>{5, 7, 5}; }; // two stacks of 5: two chances
    CHECK(pick.QuestItems(items).size() == 3);
    CHECK(pick.QuestItems(items)[2] == 5);
    CHECK(loads == 1);

    auto const bots = [&] { ++loads; return std::unordered_map<uint64_t, uint32_t>{{11, 6}}; };
    CHECK(pick.BotsAt(11, bots) == 6);
    CHECK(pick.BotsAt(12, bots) == 0);
    CHECK(loads == 2);

    TargetPick none(&bot);
    auto const nothing = [&] { ++loads; return std::vector<uint32_t>{}; };
    CHECK(none.QuestItems(nothing).empty() && none.QuestItems(nothing).empty());
    CHECK(loads == 3); // an empty answer is an answer
    {
        TargetPick const closed(nullptr); // the compare of RpgRelevanceCache 2
        CHECK(TargetPick::For(&bot) == nullptr);
    }
    CHECK(TargetPick::For(&bot) == &none);
}

static void TestWonRoll()
{
    int bot = 0, other = 0;
    CHECK(!WonItemRoll::For(&bot));
    {
        WonItemRoll won(&bot);
        CHECK(WonItemRoll::For(&bot) == &won);
        CHECK(!WonItemRoll::For(&other)); // another bot keeps its own luck
    }
    CHECK(!WonItemRoll::For(&bot));
}

static void TestLine()
{
    TakeLine();
    TheStats().craft.Count(true);
    TheStats().craft.Count(false);
    TheStats().friendly.Count(true);
    TheStats().entryZero += 3;
    TheStats().playersLetIn += 40;
    {
        ListUse list;
        auto const ask = [&](ListAsker asker, bool makes)
        {
            AskingList const asking(asker);
            if (makes)
                list.Made();
            list.Read();
        };
        ask(ListAsker::Service, true);  // nobody else reads it: alone
        ask(ListAsker::Vendor, false);
        ask(ListAsker::Service, true);  // the choice reads it in time
        ask(ListAsker::Choice, false);
        ask(ListAsker::Choice, true);   // made for the choice, read by the service question: not alone
        ask(ListAsker::Service, false);
        CHECK(AskingList::Current() == ListAsker::Other);
    }
    SkipPlayers() = 1;
    CHECK(TakeLine() == "BOTPERF cheapLookups: skipPlayers=1 craftChecks=2 craftYes=1 friendlyChecks=1 friendlyYes=1"
        " rpgTargetsChecks=0 rpgTargetsYes=0 entryZero=3 playersLetIn=40 listsForOther=0 listsForService=2 listsForVendor=0 listsForChoice=1"
        " listsForUseful=0 listsServiceAlone=1 greetAsked=0 greetNear=0 greetFound=0 greetMissed=0");

    SkipPlayers() = 0;
    CHECK(TakeLine() == "BOTPERF cheapLookups: skipPlayers=0 craftChecks=0 craftYes=0 friendlyChecks=0 friendlyYes=0"
        " rpgTargetsChecks=0 rpgTargetsYes=0 entryZero=0 playersLetIn=0 listsForOther=0 listsForService=0 listsForVendor=0 listsForChoice=0"
        " listsForUseful=0 listsServiceAlone=0 greetAsked=0 greetNear=0 greetFound=0 greetMissed=0");
}

int main()
{
    TestBags();
    TestCraftCases();
    TestFactsAskedOnce();
    TestCraftSameAsPlainRule();
    TestPickScope();
    TestRpgTargetsSameAsPlainRule();
    TestRpgTargetOddsAreTheSame();
    TestPickFacts();
    TestWonRoll();
    TestLine();
    std::printf("test_cheap_lookups: %d checks passed\n", checks);
    return 0;
}
