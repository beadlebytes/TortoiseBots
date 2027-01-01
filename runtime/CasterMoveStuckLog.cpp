// TEMPORARY, log only: AiPlayerbot.CasterMoveStuckLog. See CasterMoveStuckLog.h.
#include "playerbot/playerbot.h"
#include "CasterMoveStuckLog.h"

#include "CombatQueuePerf.h" // C3::ClassName
#include "../ai/playerbot/ServerFacade.h"
#include "../ai/playerbot/policy/combat/CasterMoveStuckPolicy.h"
#include "../ai/playerbot/strategy/values/LastMovementValue.h"
#include "../host/ModuleLog.h"

#include "Movement/MotionMaster.h"
#include "Movement/spline/MoveSpline.h"

#include <array>
#include <mutex>
#include <unordered_map>

namespace TortoiseBots {
namespace CasterMoveStuckLog {
namespace {

namespace CS = ai::CasterMoveStuck;
using ai::LastMovement;

// One entry for each bot seen since the start, so at most the bots there are. Only this file's calls lock, and never
// call out of it while they hold the lock.
struct Shard
{
    std::mutex lock;
    std::unordered_map<std::uint32_t, CS::Bot> bots;
    CS::Totals totals;
};
constexpr std::size_t kShards = 32;

std::array<Shard, kShards>& Shards()
{
    static std::array<Shard, kShards> shards; // T4: locked (each by its own mutex)
    return shards;
}
Shard& ShardOf(std::uint32_t guid) { return Shards()[guid % kShards]; }

bool On() { return CS::Conf().on.load(std::memory_order_relaxed) != 0; }
std::uint32_t MinMs() { return CS::Conf().sec.load(std::memory_order_relaxed) * 1000; }
std::uint32_t LogEveryMs() { return CS::Conf().logEverySec.load(std::memory_order_relaxed) * 1000; }

void Write(Player* bot, CS::Stretch const& stretch)
{
    std::string const line = CS::StretchLine(stretch, bot->GetName(), C3::ClassName(bot->GetClass()), bot->GetLevel());
    TB_LOG_BASIC("TortoiseBots: %s", line.c_str());
}

char const* MoveName(MovementGeneratorType type)
{
    switch (type)
    {
        case IDLE_MOTION_TYPE: return "idle";
        case CHASE_MOTION_TYPE: return "chase";
        case POINT_MOTION_TYPE: return "point";
        case FOLLOW_MOTION_TYPE: return "follow";
        case FLEEING_MOTION_TYPE:
        case TIMED_FLEEING_MOTION_TYPE: return "flee";
        case CONFUSED_MOTION_TYPE: return "confused";
        case EFFECT_MOTION_TYPE: return "effect";
        case CHARGE_MOTION_TYPE: return "charge";
        case DISTANCING_MOTION_TYPE: return "distancing";
        default: return "other";
    }
}

bool Held(Player* bot)
{
    return sServerFacade.IsFrozen(bot) || sServerFacade.IsInRoots(bot) || sServerFacade.IsFeared(bot) ||
        sServerFacade.IsCharmed(bot) || bot->IsPolymorphed() ||
        bot->HasUnitState(UNIT_STAT_CAN_NOT_REACT_OR_LOST_CONTROL) ||
        bot->HasFlag(UNIT_FIELD_FLAGS, UNIT_FLAG_SILENCED);
}

// The cheap questions first: the sight check is the only dear one, and only a moving bot in range gets there.
CS::End Judge(PlayerbotAI* ai, Player* bot, Unit* target, std::uint64_t stuckTarget, std::int64_t chaseAgoMs,
    CS::Turn& turn)
{
    if (!target)
    {
        Unit* const old = stuckTarget ? ai->GetUnit(ObjectGuid(stuckTarget)) : nullptr;
        return old && !sServerFacade.IsAlive(old) ? CS::End::TargetDead : CS::End::TargetGone;
    }
    if (!sServerFacade.IsAlive(target))
        return CS::End::TargetDead;
    if (target == bot || !sServerFacade.IsHostileTo(bot, target))
        return CS::End::NotHostile;
    turn.hostile = true;
    if (bot->IsNonMeleeSpellCasted(false, false, true))
        return CS::End::Cast;
    if (Held(bot))
        return CS::End::Held;
    // The test that refuses the cast (PlayerbotAI::CanCastSpell).
    if (!turn.flags && !turn.spline)
        return CS::End::Stopped;
    LastMovement const& movement = ai->GetAiObjectContext()->GetValue<LastMovement&>("last movement")->Get();
    std::int64_t const fleeAgoMs = movement.lastSpreadStepMs
        ? static_cast<std::int64_t>(WorldTimer::getMSTimeDiff(movement.lastSpreadStepMs, turn.nowMs)) : -1;
    if (CS::Fleeing(fleeAgoMs, turn.chase, chaseAgoMs))
        return CS::End::Flee;
    turn.targetYd = bot->GetDistance(target, SizeFactor::CombatReach);
    if (turn.targetYd > ai->GetRange("spell"))
        return CS::End::OutOfRange;
    if (!bot->IsWithinLOSInMap(target, true))
        return CS::End::NoSight;
    return CS::End::None;
}

} // namespace

void Turn(PlayerbotAI* ai)
{
    if (!On())
        return;
    Player* const bot = ai->GetBot();
    if (!bot || !bot->IsInWorld())
        return;
    std::uint32_t const guid = bot->GetGUIDLow();
    Shard& shard = ShardOf(guid);
    bool const fighting = bot->IsAlive() && sServerFacade.IsInCombat(bot);
    bool const ranged = fighting && (ai->IsRanged(bot) || PlayerbotAI::IsHeal(bot));

    CS::Turn turn;
    turn.nowMs = WorldTimer::getMSTime();
    MotionMaster* const motion = bot->GetMotionMaster();
    turn.generator = motion->GetCurrent();
    std::uint64_t stuckTarget = 0;
    std::int64_t chaseAgoMs = -1;
    {
        std::lock_guard<std::mutex> const guard(shard.lock);
        auto const it = shard.bots.find(guid);
        if (it == shard.bots.end() ? !ranged : !ranged && !it->second.InFight())
            return;
        if (it != shard.bots.end())
        {
            stuckTarget = it->second.StuckTarget();
            chaseAgoMs = it->second.ChaseAgoMs(turn.nowMs, turn.generator);
        }
    }

    std::string action;
    if (!ranged)
        turn.end = !bot->IsAlive() ? CS::End::Died : (!fighting ? CS::End::CombatOver : CS::End::NotRanged);
    else
    {
        MovementGeneratorType const type = motion->GetCurrentMovementGeneratorType();
        turn.move = MoveName(type);
        turn.chase = type == CHASE_MOTION_TYPE;
        turn.spline = !bot->movespline->Finalized();
        turn.splineId = bot->movespline->GetId();
        turn.flags = bot->m_movementInfo.GetMovementFlags() & MOVEFLAG_MASK_MOVING;
        turn.x = bot->GetPositionX();
        turn.y = bot->GetPositionY();
        turn.manaPct = bot->GetMaxPower(POWER_MANA) ? 100 * bot->GetPower(POWER_MANA) / bot->GetMaxPower(POWER_MANA) : 0;
        action = ai->LastActionName();
        turn.action = action.c_str();
        Unit* const target = ai->GetAiObjectContext()->GetValue<Unit*>("current target")->Get();
        turn.target = target ? target->GetObjectGuid().GetRawValue() : 0;
        turn.end = Judge(ai, bot, target, stuckTarget, chaseAgoMs, turn);
    }

    CS::Stretch stretch;
    bool due = false;
    {
        std::lock_guard<std::mutex> const guard(shard.lock);
        due = shard.bots[guid].Step(turn, shard.totals, MinMs(), LogEveryMs(), stretch);
    }
    if (due)
        Write(bot, stretch);
}

void NoteChase(Player* bot, std::string const& action)
{
    if (!On() || !bot)
        return;
    void const* const generator = bot->GetMotionMaster()->GetCurrent();
    std::uint32_t const guid = bot->GetGUIDLow();
    Shard& shard = ShardOf(guid);
    std::lock_guard<std::mutex> const guard(shard.lock);
    shard.bots[guid].NoteChase(WorldTimer::getMSTime(), generator, action.c_str());
}

void NoteJump(Player* bot)
{
    if (!On() || !bot)
        return;
    std::uint32_t const guid = bot->GetGUIDLow();
    Shard& shard = ShardOf(guid);
    std::lock_guard<std::mutex> const guard(shard.lock);
    shard.bots[guid].NoteJump(WorldTimer::getMSTime());
}

void NoteKnockback(Player* bot)
{
    if (!On() || !bot)
        return;
    std::uint32_t const guid = bot->GetGUIDLow();
    Shard& shard = ShardOf(guid);
    std::lock_guard<std::mutex> const guard(shard.lock);
    shard.bots[guid].NoteKnockback(WorldTimer::getMSTime());
}

void NoteRefused(Player* bot)
{
    if (!On() || !bot)
        return;
    std::uint32_t const guid = bot->GetGUIDLow();
    Shard& shard = ShardOf(guid);
    std::lock_guard<std::mutex> const guard(shard.lock);
    auto const it = shard.bots.find(guid);
    if (it != shard.bots.end())
        it->second.NoteRefused(shard.totals);
}

void NoteCast(Player* bot, std::uint32_t spellId, std::uint32_t castMs)
{
    if (!On() || !bot)
        return;
    std::uint32_t const guid = bot->GetGUIDLow();
    Shard& shard = ShardOf(guid);
    CS::Stretch stretch;
    bool due = false;
    {
        std::lock_guard<std::mutex> const guard(shard.lock);
        auto const it = shard.bots.find(guid);
        due = it != shard.bots.end() &&
            it->second.NoteCast(WorldTimer::getMSTime(), spellId, castMs, shard.totals, MinMs(), LogEveryMs(), stretch);
    }
    if (due)
        Write(bot, stretch);
}

void NoteCut(Player* bot, std::uint32_t spellId)
{
    if (!On() || !bot)
        return;
    std::uint32_t const guid = bot->GetGUIDLow();
    Shard& shard = ShardOf(guid);
    std::lock_guard<std::mutex> const guard(shard.lock);
    auto const it = shard.bots.find(guid);
    if (it != shard.bots.end())
        it->second.NoteCut(WorldTimer::getMSTime(), spellId, shard.totals);
}

std::string TakeLine(std::uint32_t sec)
{
    CS::Totals sum;
    for (Shard& shard : Shards())
    {
        std::lock_guard<std::mutex> const guard(shard.lock);
        sum.Add(shard.totals);
        shard.totals = CS::Totals();
    }
    return On() ? CS::TotalsLine(sum, sec) : std::string();
}

} // namespace CasterMoveStuckLog
} // namespace TortoiseBots
