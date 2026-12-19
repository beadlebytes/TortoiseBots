
#include "playerbot/playerbot.h"
#include <mutex>
#include "PassiveMultiplier.h"

using namespace ai;

std::list<std::string> PassiveMultiplier::allowedActions;
std::list<std::string> PassiveMultiplier::allowedParts;

PassiveMultiplier::PassiveMultiplier(PlayerbotAI* ai) : Multiplier(ai, "passive")
{
    // T5 scan: a lazy fill of a static, now once for the process (two first users could fill it at the same time).
    static std::once_flag s_actionsOnce;
    std::call_once(s_actionsOnce, [&]()
    {
        if (allowedActions.empty())
        {
            allowedActions.push_back("co");
            allowedActions.push_back("nc");
            allowedActions.push_back("load ai");
            allowedActions.push_back("save ai");
            allowedActions.push_back("list ai");
            allowedActions.push_back("reset ai");
            allowedActions.push_back("reset strats");
            allowedActions.push_back("reset values");
            allowedActions.push_back("check mount state");
            allowedActions.push_back("accept invitation");
            allowedActions.push_back("join");
            allowedActions.push_back("lfg");
        }
    });

    // T5 scan: a lazy fill of a static, now once for the process (two first users could fill it at the same time).
    static std::once_flag s_partsOnce;
    std::call_once(s_partsOnce, [&]()
    {
        if (allowedParts.empty())
        {
            allowedParts.push_back("follow");
            allowedParts.push_back("stay");
            allowedParts.push_back("chat shortcut");
        }
    });
}

float PassiveMultiplier::GetValue(Action* action)
{
    if (!action)
		return 1.0f;

    std::string name = action->getName();

    for (std::list<std::string>::iterator i = allowedActions.begin(); i != allowedActions.end(); i++)
    {
        if (name == *i)
            return 1.0f;
    }

    for (std::list<std::string>::iterator i = allowedParts.begin(); i != allowedParts.end(); i++)
    {
        if (name.find(*i) != std::string::npos)
            return 1.0f;
    }

    return 0;
}
