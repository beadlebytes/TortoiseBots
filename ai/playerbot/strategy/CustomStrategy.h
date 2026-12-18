#pragma once
#include "Strategy.h"

namespace ai
{
    class CustomStrategy : public Strategy, public Qualified
    {
    public:
        CustomStrategy(PlayerbotAI* ai) : Strategy(ai), Qualified() {}
        std::string getName() override { return "custom::" + qualifier; }
        void Reset();

    private:
        void InitNonCombatTriggers(std::list<TriggerNode*> &triggers) override;
        void InitCombatTriggers(std::list<TriggerNode*>& triggers) override;

        void LoadActionLines(uint32 owner);

    private:
        std::list<std::string> actionLines;

    public:
        // Nothing in the tree ever writes to this, so the branch that reads it
        // is never taken. Left in place because it is public and something
        // outside may yet fill it; the real caching happens below.
        static std::map<std::string, std::string> actionLinesCache;

        // Reads the lines for a qualifier again after somebody edits them (the edit's own turn).
        static void ForgetCached(std::string const& forQualifier);
        // T4.1: every custom strategy line, read once at load (BotHostAdapter::OnStartup), so no bot turn queries
        // the character DB for them (the T4 audit's "db CustomStrategy.cpp:120", R121: bots logged back in mid-run).
        static void WarmAll();
    };
}
