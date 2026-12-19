
#include "playerbot/playerbot.h"
#include "playerbot/InstanceWorldReads.h"
#include "WaitForAttackAction.h"
#include "playerbot/strategy/generic/CombatStrategy.h"
#include "../../runtime/SafeSpotStats.h"
#include <chrono>

using namespace ai;

namespace
{
// The search's bounds (planner 2026-12-18; R134 21:55: one search took 244 ms in a cramped Deadmines room, ~71
// points each with a height read, a target LOS, an LOS per enemy and a pathfind, all failing late). A point found
// early is found as before; the walk is coarser and its pathfinds are capped.
constexpr float kSafeSpotStepDeg = 15.0f;          // 5 before: ~24 points over both sides instead of ~71
constexpr uint32 kSafeSpotMaxPathfinds = 4;        // canPathTo calls per search
constexpr uint32 kSafeSpotNoneCooldownMs = 3000;   // after a search that found nothing: stay put this long

uint64 SafeSpotNowUs()
{
    return static_cast<uint64>(std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}
}

bool WaitForAttackKeepSafeDistanceAction::Execute(Event& event)
{
    Unit* target = AI_VALUE(Unit*, "current target");

    if (target && !target->IsStopped() && target->GetVictim() && target->GetVictim()->IsStopped())
        target = target->GetVictim();


    if (target && target->IsAlive())
    {
        const float safeDistance = std::max(float(target->GetCombatReach(bot, false, 0.0f) + ATTACK_DISTANCE), WaitForAttackStrategy::GetSafeDistance());
        const float safeDistanceThreshold = WaitForAttackStrategy::GetSafeDistanceThreshold();

        // A search that found nothing a moment ago: stay put, as a search that finds nothing does (its point is the
        // bot's own position), without searching the same room again (it would fail late again).
        uint32 const nowMs = WorldTimer::getMSTime();
        bool const coolingDown = noPointUntilMs && WorldTimer::getMSTimeDiff(nowMs, noPointUntilMs) <= kSafeSpotNoneCooldownMs;
        if (!coolingDown)
            noPointUntilMs = 0;

        // Find the best point around the target.
        WorldPosition bestPoint(bot);
        if (!coolingDown)
        {
            bool found = false;
            uint64 const searchStartUs = SafeSpotNowUs();
            bestPoint = GetBestPoint(target, (safeDistance - safeDistanceThreshold), safeDistance, found);
            TortoiseBots::SafeSpot::NoteSearch(SafeSpotNowUs() - searchStartUs, found);
            if (!found)
                noPointUntilMs = (nowMs + kSafeSpotNoneCooldownMs) ? nowMs + kSafeSpotNoneCooldownMs : 1;
        }
        if (bestPoint)
        {
            // Move to the best point
            return MoveTo(bestPoint.GetMapId(), bestPoint.getX(), bestPoint.getY(), bestPoint.getZ(), false, false, false, true);
        }
    }

    return false;
}

const ai::WorldPosition WaitForAttackKeepSafeDistanceAction::GetBestPoint(Unit* target, float minDistance, float maxDistance,
    bool& found) const
{
    found = false;
    uint32 pathfinds = 0;
    const Map* map = target->GetMap();
    const WorldPosition botPosition(bot);
    const WorldPosition targetPosition(target);
    const int8 startDir = urand(0, 1) * 2 - 1;
    const float radiansIncrement = (kSafeSpotStepDeg / 180.0f) * (M_PI_F);
    const float startAngle = targetPosition.GetAngleTo(botPosition) + urand(0.f,radiansIncrement) * startDir;
    const float distance = frand(minDistance, maxDistance);
    const std::list<ObjectGuid> enemies = AI_VALUE(std::list<ObjectGuid>, "possible targets no los");

    if (ai->HasStrategy("debug move", BotState::BOT_STATE_COMBAT))
    {
        for (uint32 dist = 0; dist < distance; dist++)
        {
            WorldPosition point = targetPosition + WorldPosition(0, dist * cos(startAngle), dist * sin(startAngle), 1.0f);
            Creature* wpCreature = bot->SummonCreature(1, point.getX(), point.getY(), point.getZ(), 0.0f, TEMPSPAWN_TIMED_DESPAWN, 1000.0f + dist * 100.0f);
        }
    }

    for (float tryAngle = 0.0f; tryAngle < M_PI_F; tryAngle += radiansIncrement)
    {
        // The straight-away point (tryAngle 0) once, then both sides of each step. The old `tryAngle && tryDir < 1`
        // skipped angle 0 altogether: the most direct retreat was never tried.
        for (int8 tryDir = tryAngle ? -1 : 1; tryDir < 2; tryDir += 2)
        {
            float pointAngle = startAngle;
            pointAngle += tryAngle * startDir * tryDir;

            WorldPosition point = targetPosition + WorldPosition(0, distance * cos(pointAngle), distance * sin(pointAngle), 1.0f);

            point.setZ(ai::InstanceReads::Height(point, bot));

            if (ai->HasStrategy("debug move", BotState::BOT_STATE_COMBAT))
            {
                Creature* wpCreature = bot->SummonCreature(1, point.getX(), point.getY(), point.getZ(), 0.0f, TEMPSPAWN_TIMED_DESPAWN, 5000.0f + tryAngle * 1000.0f);
            }

            // Check if the target is visible from the point
            if (!target->IsWithinLOS(point.getX(), point.getY(), point.getZ() + bot->GetCollisionHeight()))
                continue;

            // Check if the point is not surrounded by other enemies
            if (IsEnemyClose(point, enemies))
                continue;

            // Check if the bot can move to this point (the last check, and capped: a pathfind is the dear one).
            if (pathfinds >= kSafeSpotMaxPathfinds)
                return botPosition;
            ++pathfinds;
            if (!botPosition.canPathTo(point,bot))
                continue;

            if (ai->HasStrategy("debug move", BotState::BOT_STATE_COMBAT))
            {
                Creature* wpCreature = bot->SummonCreature(15631, point.getX(), point.getY(), point.getZ(), 0.0f, TEMPSPAWN_TIMED_DESPAWN, 5000.0f + tryAngle * 1000.0f);
            }

            found = true;
            return point;
        }
    }



    return botPosition;
}

bool WaitForAttackKeepSafeDistanceAction::IsEnemyClose(const WorldPosition& point, const std::list<ObjectGuid>& enemies) const
{
    for (const ObjectGuid& enemyGUID : enemies)
    {
        Unit* enemy = ai->GetUnit(enemyGUID);
        if (enemy)
        {
            // Cheap checks first: the distance, then hostility; the LOS (the dear one) only for an enemy within reach.
            const float enemyAttackRange = enemy->GetCombatReach(bot, false, 0.0f) + ATTACK_DISTANCE;
            const float distanceToPoint = WorldPosition(enemy).sqDistance(point);
            if (distanceToPoint <= (enemyAttackRange * enemyAttackRange) && enemy->IsHostileTo(bot) &&
                enemy->IsWithinLOSInMap(bot))
            {
                return true;
            }
        }
    }

    return false;
}
