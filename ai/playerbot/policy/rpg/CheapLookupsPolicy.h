#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

// Three lookups that cost most in a crowded town, each with a cheaper way to the same answer
// (AiPlayerbot.CheapLookups): "can I craft at this target" (RpgCraftTrigger), "nearest friendly players" and
// "possible rpg targets". And AiPlayerbot.RpgTargetsSkipPlayers: a travel target without an entry (0) no longer lets
// every player into "possible rpg targets" (a player's entry is 0 too).
namespace ai::cheaplookups
{
    enum : uint32_t { MODE_OFF = 0, MODE_ON = 1, MODE_CHECK = 2 }; // CHECK: on, and 1 in SAMPLE also runs the old way

    constexpr uint32_t SAMPLE = 20;
    constexpr uint64_t DIFFER_LINES = 5; // "cheapLookups differ" lines per lookup and window

    // Both set by the host adapter at start and on .reload config.
    inline std::atomic<uint32_t>& Mode()
    {
        static std::atomic<uint32_t> value{0}; // T4: atomics only
        return value;
    }

    inline std::atomic<uint32_t>& SkipPlayers()
    {
        static std::atomic<uint32_t> value{0}; // T4: atomics only
        return value;
    }

    // Counters since the last BOTPERF cheapLookups line. Bot turns write them from any thread.
    struct Lookup
    {
        std::atomic<uint64_t> checks{0};  // answers given, the old or the cheaper way
        std::atomic<uint64_t> yes{0};     // of those: "can craft here", or a list that is not empty
        std::atomic<uint64_t> sampled{0}; // answers compared with the old way (mode 2)
        std::atomic<uint64_t> differ{0};  // of those: not the same
        std::atomic<uint32_t> turn{0};    // picks the 1 in SAMPLE; never reset

        void Count(bool isYes)
        {
            checks.fetch_add(1, std::memory_order_relaxed);
            if (isYes)
                yes.fetch_add(1, std::memory_order_relaxed);
        }

        bool TakeSample(uint32_t mode)
        {
            return mode == MODE_CHECK && turn.fetch_add(1, std::memory_order_relaxed) % SAMPLE == 0;
        }

        // Counts one comparison; true = different, and one of the window's first few, so worth a log line.
        bool Compared(bool same)
        {
            sampled.fetch_add(1, std::memory_order_relaxed);
            return !same && differ.fetch_add(1, std::memory_order_relaxed) < DIFFER_LINES;
        }
    };

    struct Stats
    {
        Lookup craft;
        Lookup friendly;
        Lookup rpgTargets;
        std::atomic<uint64_t> entryZero{0};    // "possible rpg targets" searches with a travel target of entry 0
        std::atomic<uint64_t> playersLetIn{0}; // players accepted because their entry (0) matched that
    };

    inline Stats& TheStats()
    {
        static Stats stats; // T4: atomics only
        return stats;
    }

    // --- Can I craft at this target ---

    inline bool BagsTooFullToCraft(uint32_t bagSpacePct, bool itemCheat)
    {
        return bagSpacePct > (itemCheat ? 60u : 80u);
    }

    struct Recipe
    {
        uint32_t spellId;
        uint32_t focusId; // the forge, anvil, fire... it needs; 0 = none
    };

    // What the bot can craft, worked out once for all targets of one rpg target pick. The target only decides which
    // forge is at hand, so the answer is one yes/no per forge type, found when a target first asks for it.
    // Open on the stack around the pick, on the thread that runs it.
    class CraftPick
    {
    public:
        // pickOwner: the bot's AI. A trigger of another bot never uses these facts.
        explicit CraftPick(void const* pickOwner)
            : owner(pickOwner), mode(Mode().load(std::memory_order_relaxed)), outer(Current())
        {
            Current() = this;
        }

        ~CraftPick() { Current() = outer; }

        CraftPick(CraftPick const&) = delete;
        CraftPick& operator=(CraftPick const&) = delete;

        // The open pick of this bot, or nullptr: none open, another bot's, or the setting is 0.
        static CraftPick* For(void const* askingAi)
        {
            CraftPick* const pick = Current();
            return pick && pick->owner == askingAi && pick->mode != MODE_OFF ? pick : nullptr;
        }

        uint32_t PickMode() const { return mode; }

        // targetFocus: the forge type the target offers, 0 for anything that is not a forge.
        // load() gives the bot's recipes (asked once); craftable(spellId) says if the bot can and should craft it.
        template<class Load, class Craftable>
        bool Answer(uint32_t targetFocus, Load const& load, Craftable const& craftable)
        {
            if (!loaded)
            {
                recipes = load();
                loaded = true;
            }
            return Any(0, craftable) || (targetFocus && Any(targetFocus, craftable));
        }

    private:
        template<class Craftable>
        bool Any(uint32_t focusId, Craftable const& craftable)
        {
            for (std::pair<uint32_t, bool> const& known : answers)
                if (known.first == focusId)
                    return known.second;
            bool const any = std::any_of(recipes.begin(), recipes.end(), [&](Recipe const& recipe)
            {
                return recipe.focusId == focusId && craftable(recipe.spellId);
            });
            answers.emplace_back(focusId, any);
            return any;
        }

        static CraftPick*& Current()
        {
            thread_local CraftPick* current = nullptr; // T4: thread-local
            return current;
        }

        void const* owner;
        uint32_t mode;
        CraftPick* outer;
        bool loaded = false;
        std::vector<Recipe> recipes;
        std::vector<std::pair<uint32_t, bool>> answers;
    };

    // --- Possible rpg targets: is this unit one ---
    // Facts: EntryMatches() (the travel target's entry), IsPlayer(), IsSpiritHealer(), HasRpgFlag(), and the two dear
    // ones, IsHostile() and IsFriendly(). rollFriend / rollAny: the dice for a unit without an rpg flag (24%, only if
    // friendly; 4%, any).

    // Setting 0: hostile is asked for every unit.
    template<class Facts, class RollFriend, class RollAny>
    bool AcceptRpgTargetOld(Facts const& unit, RollFriend const& rollFriend, RollAny const& rollAny)
    {
        if (unit.EntryMatches())
            return true;
        if (unit.IsHostile() || unit.IsPlayer())
            return false;
        if (unit.IsSpiritHealer())
            return false;
        if (unit.HasRpgFlag())
            return true;
        if (rollFriend() && unit.IsFriendly())
            return true;
        return rollAny();
    }

    // The same answer for the same dice. The dice come first: about 73 in 100 units without an rpg flag lose both and
    // need no hostile or friendly check.
    template<class Facts, class RollFriend, class RollAny>
    bool AcceptRpgTarget(Facts const& unit, RollFriend const& rollFriend, RollAny const& rollAny)
    {
        if (unit.EntryMatches())
            return true;
        if (unit.IsPlayer() || unit.IsSpiritHealer())
            return false;
        if (unit.HasRpgFlag())
            return !unit.IsHostile();
        bool const forFriend = rollFriend();
        bool const forAny = rollAny();
        if (!forFriend && !forAny)
            return false;
        if (unit.IsHostile())
            return false;
        return forAny || unit.IsFriendly();
    }

    // The answer without chance, for comparing the two: bit 0 = yes if both dice lose, bit 1 = if only the first wins,
    // bit 2 = if only the second wins. 0 = never a target.
    template<bool Old, class Facts>
    uint8_t RpgTargetOdds(Facts const& unit)
    {
        auto const answer = [&unit](bool forFriend, bool forAny)
        {
            auto const rollFriend = [forFriend] { return forFriend; };
            auto const rollAny = [forAny] { return forAny; };
            if constexpr (Old)
                return AcceptRpgTargetOld(unit, rollFriend, rollAny);
            else
                return AcceptRpgTarget(unit, rollFriend, rollAny);
        };
        return static_cast<uint8_t>((answer(false, false) ? 1 : 0) | (answer(true, false) ? 2 : 0) |
            (answer(false, true) ? 4 : 0));
    }

    // "BOTPERF cheapLookups: ..." for the window; resets it. Each lookup prints checks/yes/sampled/differ. Printed in
    // every window, also with both settings at 0 (then sampled and differ are 0).
    inline std::string TakeLine()
    {
        Stats& s = TheStats();
        auto take = [](std::atomic<uint64_t>& value)
        {
            return static_cast<unsigned long long>(value.exchange(0, std::memory_order_relaxed));
        };
        auto lookup = [&take](char const* name, Lookup& l)
        {
            unsigned long long const checks = take(l.checks), yes = take(l.yes), sampled = take(l.sampled),
                differ = take(l.differ);
            char part[160];
            std::snprintf(part, sizeof(part), " %sChecks=%llu %sYes=%llu %sSampled=%llu %sDiffer=%llu",
                name, checks, name, yes, name, sampled, name, differ);
            return std::string(part);
        };
        std::string line = "BOTPERF cheapLookups: mode=" + std::to_string(Mode().load(std::memory_order_relaxed)) +
            " skipPlayers=" + std::to_string(SkipPlayers().load(std::memory_order_relaxed));
        line += lookup("craft", s.craft);
        line += lookup("friendly", s.friendly);
        line += lookup("rpgTargets", s.rpgTargets);
        line += " entryZero=" + std::to_string(take(s.entryZero));
        line += " playersLetIn=" + std::to_string(take(s.playersLetIn));
        return line;
    }
}
