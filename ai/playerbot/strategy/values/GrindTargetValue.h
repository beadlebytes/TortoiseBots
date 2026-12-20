#pragma once
#include "playerbot/PlayerbotAI.h"
#include "playerbot/strategy/AiObjectContext.h"
#include "playerbot/strategy/Value.h"
#include "TargetValue.h"
#include "playerbot/policy/travel/EliteMeetingPolicy.h"

namespace ai
{

    class GrindTargetValue : public TargetValue
	{
	public:
        GrindTargetValue(PlayerbotAI* ai, std::string name = "grind target") : TargetValue(ai, name, 2) { this->keepLegacyRefresh = true; }

    public:
        Unit* Calculate() override;
        static bool IsAllowedInstanceTarget(PlayerbotAI* ai, Unit* target);

    private:
        int GetTargetingPlayerCount(Unit* unit);
        Unit* FindTargetForGrinding(int assistCount);
        // Idle-starter fallback: a wider live scan for the nearest in-cap
        // XP mob when the normal pick came back empty and the bot holds no
        // travel destination. Throttled per bot (see
        // GRIND_IDLE_FALLBACK_INTERVAL_MS) so a stranded pool does not pay
        // the wider grid visit every tick.
        Unit* FindIdleFallbackTarget();
        uint32 lastIdleFallbackMs = 0;
    };

    // The nearest live hostile elite in sight that a solo pool bot must not
    // fight (same band or above). Spawn data misses patrolling elites, so this
    // reads where they are now.
    class DangerousEliteValue : public UnitCalculatedValue
    {
    public:
        DangerousEliteValue(PlayerbotAI* ai, std::string name = "dangerous elite") : UnitCalculatedValue(ai, name, 1) {}
        Unit* Calculate() override;
    };

    // The nearest live hostile elite that walks around, of any level (solo pool bots only). Reads a target list the
    // bot's fight or grind already keeps, so it adds no scan.
    class RoamingEliteValue : public UnitCalculatedValue
    {
    public:
        RoamingEliteValue(PlayerbotAI* ai, std::string name = "roaming elite") : UnitCalculatedValue(ai, name, 1) {}
        Unit* Calculate() override;
    };

    // EliteAvoidEarly: every live hostile elite around a solo pool bot, standing or walking, of any level. Same lists as
    // "roaming elite", so no scan; no line of sight test, since that depends on who is looked at.
    class HostileElitesValue : public ObjectGuidListCalculatedValue
    {
    public:
        HostileElitesValue(PlayerbotAI* ai, std::string name = "hostile elites") : ObjectGuidListCalculatedValue(ai, name, 1) {}
        std::list<ObjectGuid> Calculate() override;
    };

    class EliteMeetingsValue : public ManualSetValue<EliteMeetings&>
    {
    public:
        EliteMeetingsValue(PlayerbotAI* ai) : ManualSetValue<EliteMeetings&>(ai, data) {}

    private:
        EliteMeetings data;
    };
}
