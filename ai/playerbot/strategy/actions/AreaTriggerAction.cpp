
#include "playerbot/playerbot.h"
#include "AreaTriggerAction.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/RandomBotFacade.h"
#include "playerbot/BoundRunMapGuard.h"
#include "../../../../runtime/CommandedGroupQuery.h"
#include "playerbot/TravelNode.h"
#include "host/ModuleLog.h"
#include "runtime/T4ParallelAudit.h"

using namespace ai;

bool ReachAreaTriggerAction::Execute(Event& event)
{
    Player* requester = event.GetOwner() ? event.GetOwner() : GetMaster();
    uint32 triggerId;

    if (ai->IsRealPlayer()) //Do not trigger own area trigger.
        return false;

    WorldPacket p(event.GetPacket());
    p.rpos(0);
    p >> triggerId;

    AreaTriggerEntry const* atEntry = sAreaTriggerStore.LookupEntry(triggerId);
    if(!atEntry)
        return false;

    // Only a portal (a teleport trigger) is worth walking to: an inn, an
    // exploration point or a building entrance is the master's own, and
    // chasing each one pulled the bots off follow with a "Wait for me".
    AreaTriggerTeleport const* exitTele = sObjectMgr.GetAreaTriggerTeleport(triggerId);
    if (!exitTele)
        return false;
    if (ai::BoundRunRefusesMapChange(bot->GetMapId(), exitTele->destination.mapId,
            TortoiseBots::BotCommands::BoundRunPlanMap(bot)))
        return false; // the bot does not walk to the player's portal

    if (bot->GetMapId() != atEntry->mapid || bot->GetDistance(atEntry->x, atEntry->y, atEntry->z) > sPlayerbotAIConfig.sightDistance)
    {
        ai->TellError(requester, "I won't follow: too far away");
        return true;
    }

    // The portal's own walk, checked: with no real navmesh path to it the
    // bot holds instead of cutting through walls (WalkChecked refuses).
    if (!WalkChecked(WorldPosition(atEntry->mapid, atEntry->x, atEntry->y, atEntry->z)))
        return false;
    const float distance = bot->GetDistance(atEntry->x, atEntry->y, atEntry->z, SizeFactor::None);
    const float duration = 1000.0f * distance / bot->GetSpeed(MOVE_RUN) + sPlayerbotAIConfig.reactDelay;
    ai->TellError(requester, "Wait for me");
    SetDuration(duration);
    context->GetValue<LastMovement&>("last area trigger")->Get().lastAreaTrigger = triggerId;

    return true;
}



bool AreaTriggerAction::Execute(Event& event)
{
    LastMovement& movement = context->GetValue<LastMovement&>("last area trigger")->Get();

    // T4s S-a: an exit portal or entrance (HandleAreaTriggerOpcode, a far teleport) is a world-thread step. The trigger
    // stays armed and fires on the bot's next turn, which the ask puts in the serial rest.
    // (T5-W W1: an observe-only turn counts the ask and runs on.)
    if (movement.lastAreaTrigger && TortoiseBots::T4::DeferToSerialTurn(bot->GetGUIDLow(), "area trigger"))
        return false;

    uint32 triggerId = movement.lastAreaTrigger;
    movement.lastAreaTrigger = 0;

    AreaTriggerEntry const* atEntry = sAreaTriggerStore.LookupEntry(triggerId);
    if(!atEntry)
        return false;

    AreaTrigger const* at = sObjectMgr.GetAreaTrigger(triggerId);
    if (!at)
        return true;
    if (AreaTriggerTeleport const* exitTele = sObjectMgr.GetAreaTriggerTeleport(triggerId))
        if (ai::BoundRunRefusesMapChange(bot->GetMapId(), exitTele->destination.mapId,
                TortoiseBots::BotCommands::BoundRunPlanMap(bot)))
            return true; // the trigger is not fired; lastAreaTrigger is already 0

    WorldPosition const before(bot);
    WorldPacket p(CMSG_AREATRIGGER);
    p << triggerId;
    p.rpos(0);
    bot->GetSession()->HandleAreaTriggerOpcode(p);

    // A refused teleport (missing item or level) leaves the bot standing in the
    // trigger, and the route planner kept sending it back: the Booty Bay
    // transpolyporter held 13 bots ~8 min each (live 2026-10-09).
    if (!bot->IsBeingTeleported() && bot->GetMapId() == before.GetMapId() && WorldPosition(bot).distance(before) < 1.0f)
    {
        // Masterless pool bots skip the requirement of an open-world exit
        // (transponder pads and the like) and ride it anyway; dungeon entrances
        // keep their level gate. AiPlayerbot.TravelTriggerCheck 1: not when the bot does not meet
        // the trigger's condition (no transponder); every other refusal (leaving a raid in combat) as before.
        AreaTriggerTeleport const* tele = sObjectMgr.GetAreaTriggerTeleport(triggerId);
        TravelTrigger::Answer const answer = AskAreaTrigger(bot, triggerId);
        auto const note = [&](char const* what)
        {
            if (answer.forbidden)
                TB_LOG_BASIC("TortoiseBots: travel trigger %s: trigger %u, condition %u not met, %s", bot->GetName(), triggerId,
                    tele->requiredCondition, what);
        };
        bool const stays = answer.forbidden && TravelTrigger::Check().load(std::memory_order_relaxed);
        if (!stays && tele && WorldPosition(tele->destination.mapId, 0, 0, 0).isOverworld() &&
            !ai->HasRealPlayerMaster() && sRandomBotFacade.IsFreeBot(bot) && bot->IsAlive() &&
            bot->TeleportTo(tele->destination.mapId, tele->destination.x, tele->destination.y, tele->destination.z, tele->destination.o))
        {
            note("teleported");
            return true;
        }

        // Otherwise close the trigger for this bot for 30 min; TravelNodePath::getCost skips it.
        SET_AI_VALUE2(time_t, "manual time", "area trigger refused::" + std::to_string(triggerId), time(0) + 30 * MINUTE);
        note("closed for 30 min");
    }

    return true;
}
