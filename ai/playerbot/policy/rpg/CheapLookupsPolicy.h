#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <unordered_map>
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

    // Who reads "possible rpg targets" (temporary, log only: would a search of their own pay for the service questions?).
    enum class ListAsker : uint8_t
    {
        Other,   // mounting up, a nearby quest taker, the ordered errand window
        Service, // "nearby service target"
        Vendor,  // is a vendor in reach
        Choice,  // the choice of an rpg target
        Useful,  // is that choice useful at all
        Count
    };

    // Names the asker while it reads the list, on its thread.
    class AskingList
    {
    public:
        explicit AskingList(ListAsker asker) : outer(Current()) { Current() = asker; }
        ~AskingList() { Current() = outer; }
        AskingList(AskingList const&) = delete;
        AskingList& operator=(AskingList const&) = delete;

        static ListAsker& Current()
        {
            thread_local ListAsker current = ListAsker::Other; // T4: thread-local
            return current;
        }

    private:
        ListAsker outer;
    };

    struct Stats
    {
        Lookup craft;
        Lookup friendly;
        Lookup rpgTargets;
        std::atomic<uint64_t> entryZero{0};    // "possible rpg targets" searches with a travel target of entry 0
        std::atomic<uint64_t> playersLetIn{0}; // players accepted because their entry (0) matched that
        std::atomic<uint64_t> listsMade[size_t(ListAsker::Count)]{}; // "possible rpg targets" lists, by who had it made
        std::atomic<uint64_t> greetAsked{0};  // "new player nearby" asked with RpgRelevanceCache on
        std::atomic<uint64_t> greetNear{0};   // a real player or a test anchor was near, so the list was read
        std::atomic<uint64_t> greetFound{0};  // meetings: the greet action found somebody new, at any RpgRelevanceCache
        std::atomic<uint64_t> greetMissed{0}; // RpgRelevanceCache 2: nobody near, but the list had somebody
        std::atomic<uint64_t> serviceAlone{0}; // made for the service questions and read by nobody else until gone
    };

    inline Stats& TheStats()
    {
        static Stats stats; // T4: atomics only
        return stats;
    }

    // One bot's "possible rpg targets" list, from made to made anew: who had it made, and did anybody but the two
    // service questions read it. Only the thread of the bot's turn touches it.
    class ListUse
    {
    public:
        ~ListUse() { End(); }

        void Made()
        {
            End();
            live = true;
            maker = AskingList::Current();
            others = !ForService(maker);
            TheStats().listsMade[size_t(maker)].fetch_add(1, std::memory_order_relaxed);
        }

        void Read() { others = others || !ForService(AskingList::Current()); }

    private:
        static bool ForService(ListAsker asker) { return asker == ListAsker::Service || asker == ListAsker::Vendor; }

        void End()
        {
            if (live && !others)
                TheStats().serviceAlone.fetch_add(1, std::memory_order_relaxed);
            live = false;
        }

        bool live = false;
        bool others = false;
        ListAsker maker = ListAsker::Other;
    };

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

    // What one rpg target pick works out once for all its targets, each when a target first asks for it: what the bot
    // can craft, its quest items, and how many bots near it go for which target.
    // Crafting: the target only decides which forge is at hand, so the answer is one yes/no per forge type.
    // Open on the stack around the pick, on the thread that runs it, and gone with it: nothing here can go stale.
    class TargetPick
    {
    public:
        // pickOwner: the bot's AI. A trigger of another bot never uses these facts. nullptr: nobody's pick, so that
        // everything asked inside it goes the way without a pick.
        explicit TargetPick(void const* pickOwner)
            : owner(pickOwner), outer(Current())
        {
            Current() = this;
        }

        ~TargetPick() { Current() = outer; }

        TargetPick(TargetPick const&) = delete;
        TargetPick& operator=(TargetPick const&) = delete;

        // The open pick of this bot, or nullptr: none open, or another bot's.
        static TargetPick* For(void const* askingAi)
        {
            TargetPick* const pick = Current();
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

        // The bot's quest items, one entry for each stack. load() gives their ids (asked once). Ids, not items: a
        // gossip script may take an item away during the pick.
        template<class Load>
        std::vector<uint32_t> const& QuestItems(Load const& load)
        {
            if (!questItemsLoaded)
            {
                questItems = load();
                questItemsLoaded = true;
            }
            return questItems;
        }

        // How many bots near this one have `target` (a raw guid) as their rpg target. load() counts them all (asked once).
        template<class Load>
        uint32_t BotsAt(uint64_t target, Load const& load)
        {
            if (!botsLoaded)
            {
                botsByTarget = load();
                botsLoaded = true;
            }
            auto const found = botsByTarget.find(target);
            return found == botsByTarget.end() ? 0 : found->second;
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

        static TargetPick*& Current()
        {
            thread_local TargetPick* current = nullptr; // T4: thread-local
            return current;
        }

        void const* owner;
        TargetPick* outer;
        bool loaded = false;
        std::vector<Recipe> recipes;
        std::vector<std::pair<uint32_t, bool>> answers;
        bool questItemsLoaded = false;
        std::vector<uint32_t> questItems;
        bool botsLoaded = false;
        std::unordered_map<uint64_t, uint32_t> botsByTarget;
    };

    // RpgRelevanceCache 2 only: while one is open, "can I use this quest item on the target" has its 1 in 21 roll won,
    // so the old and the new way can be compared without luck. On the stack, for one bot, on the thread that asks.
    class WonItemRoll
    {
    public:
        explicit WonItemRoll(void const* ownerAi) : owner(ownerAi), outer(Current()) { Current() = this; }
        ~WonItemRoll() { Current() = outer; }
        WonItemRoll(WonItemRoll const&) = delete;
        WonItemRoll& operator=(WonItemRoll const&) = delete;

        // The open one of this bot, or nullptr.
        static WonItemRoll* For(void const* askingAi)
        {
            WonItemRoll* const roll = Current();
            return roll && roll->owner == askingAi ? roll : nullptr;
        }

        bool usable = false; // an item could be used on the target

    private:
        static WonItemRoll*& Current()
        {
            thread_local WonItemRoll* current = nullptr; // T4: thread-local
            return current;
        }

        void const* owner;
        WonItemRoll* outer;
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
        char const* const askers[] = { "Other", "Service", "Vendor", "Choice", "Useful" };
        static_assert(sizeof(askers) / sizeof(askers[0]) == size_t(ListAsker::Count), "a name for each asker");
        for (size_t i = 0; i < size_t(ListAsker::Count); ++i)
            line += std::string(" listsFor") + askers[i] + "=" + std::to_string(take(s.listsMade[i]));
        line += " listsServiceAlone=" + std::to_string(take(s.serviceAlone));
        line += " greetAsked=" + std::to_string(take(s.greetAsked));
        line += " greetNear=" + std::to_string(take(s.greetNear));
        line += " greetFound=" + std::to_string(take(s.greetFound));
        line += " greetMissed=" + std::to_string(take(s.greetMissed));
        return line;
    }
}
