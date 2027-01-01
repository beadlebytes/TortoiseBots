#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

// The three lookups that cost most in a crowded town: "can I craft at this target" (RpgCraftTrigger), "nearest friendly
// players" and "possible rpg targets". And AiPlayerbot.RpgTargetsSkipPlayers: a travel target without an entry (0) no
// longer lets every player into "possible rpg targets" (a player's entry is 0 too).
namespace ai::cheaplookups
{
    // Set by the host adapter at start and on .reload config.
    inline std::atomic<uint32_t>& SkipPlayers()
    {
        static std::atomic<uint32_t> value{0}; // T4: atomics only
        return value;
    }

    // Counters since the last BOTPERF cheapLookups line. Bot turns write them from any thread.
    struct Lookup
    {
        std::atomic<uint64_t> checks{0};  // answers given
        std::atomic<uint64_t> yes{0};     // of those: "can craft here", or a list that is not empty

        void Count(bool isYes)
        {
            checks.fetch_add(1, std::memory_order_relaxed);
            if (isYes)
                yes.fetch_add(1, std::memory_order_relaxed);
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
            : owner(pickOwner), outer(Current())
        {
            Current() = this;
        }

        ~CraftPick() { Current() = outer; }

        CraftPick(CraftPick const&) = delete;
        CraftPick& operator=(CraftPick const&) = delete;

        // The open pick of this bot, or nullptr: none open, or another bot's.
        static CraftPick* For(void const* askingAi)
        {
            CraftPick* const pick = Current();
            return pick && pick->owner == askingAi ? pick : nullptr;
        }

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
        CraftPick* outer;
        bool loaded = false;
        std::vector<Recipe> recipes;
        std::vector<std::pair<uint32_t, bool>> answers;
    };

    // --- Possible rpg targets: is this unit one ---
    // Facts: EntryMatches() (the travel target's entry), IsPlayer(), IsSpiritHealer(), HasRpgFlag(), and the two dear
    // ones, IsHostile() and IsFriendly(). rollFriend / rollAny: the dice for a unit without an rpg flag (24%, only if
    // friendly; 4%, any).

    // The dice come before the dear checks: about 73 in 100 units without an rpg flag lose both and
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

    // "BOTPERF cheapLookups: ..." for the window; resets it. Each lookup prints checks/yes.
    inline std::string TakeLine()
    {
        Stats& s = TheStats();
        auto take = [](std::atomic<uint64_t>& value)
        {
            return static_cast<unsigned long long>(value.exchange(0, std::memory_order_relaxed));
        };
        auto lookup = [&take](char const* name, Lookup& l)
        {
            unsigned long long const checks = take(l.checks), yes = take(l.yes);
            char part[96];
            std::snprintf(part, sizeof(part), " %sChecks=%llu %sYes=%llu", name, checks, name, yes);
            return std::string(part);
        };
        std::string line = "BOTPERF cheapLookups: skipPlayers=" + std::to_string(SkipPlayers().load(std::memory_order_relaxed));
        line += lookup("craft", s.craft);
        line += lookup("friendly", s.friendly);
        line += lookup("rpgTargets", s.rpgTargets);
        line += " entryZero=" + std::to_string(take(s.entryZero));
        line += " playersLetIn=" + std::to_string(take(s.playersLetIn));
        return line;
    }
}
