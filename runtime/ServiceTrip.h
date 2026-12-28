#pragma once
// What a service does when it puts its own walk in place of a pool bot's trip (TownDuelService, OpenGroupService,
// EventHelpService, the director's steer in BotManager, the walk test).
// World thread. The includer has playerbot.h, TravelMgr.h, WorldPosition.h and strategy/values/TravelValues.h.

#include <string>
#include <utility>
#include <vector>

namespace TortoiseBots
{
namespace ServiceTrip
{

inline ai::TravelTarget* TargetOf(::PlayerbotAI* ai)
{
    return ai && ai->GetAiObjectContext() ? ai->GetAiObjectContext()->GetValue<ai::TravelTarget*>("travel target")->Get() : nullptr;
}

inline void ForgetFlags(::PlayerbotAI* ai)
{
    ai->GetAiObjectContext()->GetValue<bool>("travel target active")->Reset();
    ai->GetAiObjectContext()->GetValue<bool>("travel target traveling")->Reset();
}

// The errand of the bot's old trip, for a target that is a point and no errand of its own.
inline void DropErrand(::PlayerbotAI* ai, ai::TravelTarget* target)
{
    // A condition that turns false, or a group member now in another group, ends the walk.
    target->SetConditions({});
    target->SetGroupCopy(ai::GuidPosition());
    // A service purpose (mail, vendor, ...) counts the point as reached up to 10 yd short of it (ServiceTripAtPoint).
    ai->GetAiObjectContext()->GetValue<std::string>("manual string", "future travel purpose")->Reset();
}

// What the bot's old trip leaves behind when another target takes its place; the walk would still act on it.
inline void DropOld(::PlayerbotAI* ai, ai::TravelTarget* target)
{
    DropErrand(ai, target);
    // A flight plan sends it to the flight master.
    ai::AiObjectContext* const context = ai->GetAiObjectContext();
    context->GetValue<int32>("manual int", "flight from node")->Set(0);
    context->GetValue<int32>("manual int", "flight to node")->Set(0);
}

// No trip at all: the bot chooses its next one itself.
inline void Clear(::PlayerbotAI* ai, ai::TravelTarget* target)
{
    MaNGOS::Singleton<ai::TravelMgr>::Instance().SetNullTravelTarget(target);
    target->SetForced(false);
    target->SetConditions({});
    ForgetFlags(ai);
}

inline void Wake(::PlayerbotAI* ai)
{
    ai->ClearActionClock();
    ai->RequestTurnWake();
}

// A setting: the live file's text (entries: PlayerbotAIConfig::FindConfigEntries), else what was read at the start.
inline std::string ReadSetting(std::vector<std::pair<std::string, std::string>> const& entries, char const* name, char const* fallback)
{
    std::string value;
    for (auto const& entry : entries)
        if (entry.first == name)
            value = entry.second;
    return value.empty() ? sConfig.GetStringDefault(name, fallback) : value;
}

} // namespace ServiceTrip
} // namespace TortoiseBots
