/*
 * The TownVisit row in bot_events.csv: one for each visit that is over (docs/server/settings/logging.md). Always on.
 */
#ifndef TORTOISEBOTS_TOWN_VISIT_LOG_H
#define TORTOISEBOTS_TOWN_VISIT_LOG_H

#include "TownVisit.h"
#include "playerbot/GuidPosition.h"
#include "playerbot/PlayerbotAI.h"
#include "playerbot/PlayerbotAIConfig.h"

#include <cmath>
#include <cstdio>
#include <string>

namespace TortoiseBots
{
namespace TownVisit
{
// Diagnostic (round 2 of the town visits): who moved a bot that left without a word. Read when that is found, so up to
// 10 seconds after it left. Only `away` rows have it.
inline std::string AwayText(PlayerbotAI* ai, Visit const& visit)
{
    Player* const bot = ai->GetBot();
    if (!bot)
        return " movedYd=-1 act=- npc=-";
    int movedYd = -1; // it never arrived, or another map
    if (visit.startMs && bot->GetMapId() == visit.map)
        movedYd = int(std::hypot(bot->GetPositionX() - visit.atX, bot->GetPositionY() - visit.atY));
    std::string act = ai->LastActionNames(); // newest>older>oldest
    for (char& c : act)
        if (c == ' ' || c == ',' || c == '"' || c == '=')
            c = '_';
    std::string npc = "-";
    if (ai->GetAiObjectContext())
    {
        ai::GuidPosition const target = ai->GetAiObjectContext()->GetValue<ai::GuidPosition>("rpg target")->Get();
        if (target)
            npc = target.GetRawValue() == visit.target ? "same" :
                (target.IsGameObject() ? "object:" : target.IsPlayer() ? "player:" : "npc:") + std::to_string(target.GetEntry());
    }
    return " movedYd=" + std::to_string(movedYd) + " act=" + act + " npc=" + npc;
}
inline void LogEnd(PlayerbotAI* ai, Closed const& visit, End end, uint32_t nowMs)
{
    if (!visit || !ai)
        return;
    bool const arrived = visit->startMs != 0;
    char where[96], how[96], step[48];
    std::snprintf(where, sizeof(where), "yd=%.1f aim=%.1f way=%s", visit->yd, visit->aim.yd, visit->aim.way);
    std::snprintf(how, sizeof(how), "stay=%d spot=%d pauseSec=%u standSec=%u walkSec=%d", int(visit->nearStay),
        int(visit->held.spotId != 0), unsigned(visit->longMs / 1000), unsigned(visit->held.standMs / 1000),
        visit->held.spotId ? int(((arrived ? visit->held.arrivedMs : nowMs) - visit->held.pickMs) / 1000) : -1);
    std::snprintf(step, sizeof(step), " step=%s fromYd=%.1f", StepName(visit->step), visit->fromYd);
    sPlayerbotAIConfig.logEvent(ai, "TownVisit", visit->what,
        std::to_string(arrived ? int((nowMs - visit->startMs) / 1000) : -1), EndName(end), where,
        std::string(how) + step + (end == End::Away ? AwayText(ai, *visit) : std::string()));
}
// Both the visit and the city spot of a bot.
inline void EndAll(PlayerbotAI* ai, uint32_t guid, End end, uint32_t nowMs)
{
    Service& visits = Service::Instance();
    if (!visits.MayHave(guid))
        return;
    LogEnd(ai, visits.Close(guid), end, nowMs);
    LogEnd(ai, visits.CloseSpot(guid), end, nowMs);
}
} // namespace TownVisit
} // namespace TortoiseBots

#endif
