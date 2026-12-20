#pragma once
#include "NonCombatStrategy.h"

namespace ai
{
    class GrindingStrategy : public NonCombatStrategy
    {
    public:
        GrindingStrategy(PlayerbotAI* ai) : NonCombatStrategy(ai) {}
        std::string getName() override { return "grind"; }
        int GetType() override { return STRATEGY_TYPE_DPS; }

    private:
        void InitNonCombatTriggers(std::list<TriggerNode*> &triggers) override;
    };

    // Combat engine, pool bots: break off from a fight when a roaming elite comes close. Not part of "grind": other
    // code reads "grind" in the combat engine as a signal.
    class AvoidEliteInCombatStrategy : public Strategy
    {
    public:
        AvoidEliteInCombatStrategy(PlayerbotAI* ai) : Strategy(ai) {}
        std::string getName() override { return "avoid elite in combat"; }
#ifdef GenerateBotHelp
        virtual std::string GetHelpName() { return "avoid elite in combat"; } //Must equal iternal name
        virtual std::string GetHelpDescription() {
            return "This strategy will make a solo random bot step away from a roaming elite during a fight.";
        }
        virtual std::vector<std::string> GetRelatedStrategies() { return { "grind", "flee" }; }
#endif
    private:
        void InitCombatTriggers(std::list<TriggerNode*> &triggers) override;
    };
}
