// R7 J1 travel-jump bursts. See TravelJump.h and runtime/policy/movement/TravelJumpPolicy.h.
#include "playerbot/playerbot.h"
#include "TravelJump.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/ServerFacade.h"
#include "playerbot/JumpPolicy.h"
#include "Config/Config.h"
#include "../../../../runtime/policy/movement/JumpSearchPolicy.h"
#include "Movement/MotionMaster.h"
#include "Movement/spline/MoveSplineInit.h"
#include "Movement/spline/MoveSpline.h"

using namespace ai;
namespace TJ = ai::TravelJumpPolicy;

namespace
{
    constexpr float kGravity = TJ::kGravityYd;

    TJ::BurstState& State(PlayerbotAI* ai)
    {
        return ai->GetAiObjectContext()->GetValue<TJ::BurstState&>("travel jump state")->Get();
    }

    TJ::GateFacts Facts(PlayerbotAI* ai, Player* bot)
    {
        TJ::GateFacts f;
        f.alive = bot->IsAlive() && bot->IsInWorld();
        f.jumpy = TJ::IsJumpy(bot->GetObjectGuid().GetRawValue(), TJ::Cfg().sharePer10k.load(std::memory_order_relaxed));
        f.mapAllowed = ai::JumpAllowedOnMap(bot->FindMap() && bot->GetMap()->IsDungeon(), false);
        f.walking = bot->IsWalking();
        f.combat = bot->IsInCombat();
        f.water = bot->IsInWater() || bot->IsUnderwater() || bot->IsSwimming();
        f.transport = bot->GetTransport() != nullptr || bot->IsTaxiFlying();
        f.playerNear = ai->HasPlayerNearby();
        f.moving = sServerFacade.isMoving(bot) &&
            bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == POINT_MOTION_TYPE;
        return f;
    }

    // The travel spline still ahead of the bot (its remaining points), or empty.
    std::vector<TJ::Point> LiveRoute(Player* bot)
    {
        std::vector<TJ::Point> out;
        if (bot->GetMotionMaster()->GetCurrentMovementGeneratorType() != POINT_MOTION_TYPE)
            return out;
        Movement::MoveSpline const* ms = bot->movespline;
        if (!ms || ms->Finalized() || ms->isCyclic())
            return out;
        int32 const last = static_cast<int32>(ms->CountSplinePoints());
        for (int32 i = ms->_currentSplineIdx() + 1; i <= last; ++i)
        {
            G3D::Vector3 const p = ms->GetPoint(static_cast<uint32>(i));
            out.push_back({p.x, p.y, p.z});
        }
        return out;
    }

    // Drops the route points the bot has already passed (nearer than the next one
    // and behind it), so a resumed path never walks back.
    void TrimPassed(Player* bot, std::vector<TJ::Point>& pts)
    {
        float const bx = bot->GetPositionX(), by = bot->GetPositionY();
        while (pts.size() > 1)
        {
            float const ax = pts[0].x - bx, ay = pts[0].y - by;
            float const nx = pts[1].x - pts[0].x, ny = pts[1].y - pts[0].y;
            // past pts[0] when the bot lies beyond it along the next leg
            if (ax * nx + ay * ny < 0.0f)
                pts.erase(pts.begin());
            else
                break;
        }
    }

    float JumpLengthYd(Player* bot)
    {
        return bot->GetSpeed(MOVE_RUN) * 2.0f * sPlayerbotAIConfig.jumpVSpeed / kGravity;
    }

    // TravelJumpTurnShare: the jump that just started gets one full turn in the air.
    // from and homeO are the bot's own at take-off (DoJump has moved it since).
    void MaybeStartSpin(PlayerbotAI* ai, Player* bot, TJ::BurstState& s, TJ::Point const& from, float homeO, uint32 now)
    {
        s.spin.on = false;
        uint32 const share = TJ::Cfg().turnSharePer10k.load(std::memory_order_relaxed);
        if (!share || urand(0, 9999) >= share)
            return;
        WorldPosition const land = ai->GetJumpDestination();
        MovementInfo::JumpInfo const& jump = bot->m_movementInfo.jump;
        s.spin.homeO = homeO;
        s.spin.dir = urand(0, 1) ? 1.0f : -1.0f;
        s.spin.from = from;
        s.spin.land = TJ::Point{land.getX(), land.getY(), land.getZ()};
        s.spin.cosA = jump.cosAngle;
        s.spin.sinA = jump.sinAngle;
        s.spin.hSpeed = jump.xyspeed;
        s.spin.vSpeed = -jump.zspeed;
        if (TJ::StartSpin(s.spin, now))
            TJ::Count(TJ::Counters().turns);
    }

    // One step of the turn: a facing update with the place on the arc, as a player's
    // client sends it. Goes the same way as the jump and the landing, so the order holds.
    void SpinStep(PlayerbotAI* ai, Player* bot, TJ::BurstState& s, uint32 now)
    {
        if (!s.spin.on)
            return;
        WorldPosition const land = ai->GetJumpDestination();
        if (land.getX() != s.spin.land.x || land.getY() != s.spin.land.y || !bot->m_movementInfo.HasMovementFlag(MOVEFLAG_JUMPING))
        {
            // Another jump took over (knockback).
            TJ::Count(TJ::Counters().turnsCut);
            s.spin.on = false;
            bot->SetOrientation(s.spin.homeO);
            return;
        }
        if (!TJ::SpinDue(s.spin, now))
            return;
        uint32 const elapsed = now - s.spin.takeoffMs;
        TJ::Point const p = TJ::SpinPlace(s.spin, elapsed);
        MovementInfo info = bot->m_movementInfo;
        info.ChangePosition(p.x, p.y, p.z, TJ::SpinFacing(s.spin, elapsed));
        info.UpdateTime(now);
        info.fallTime = elapsed;
        WorldPacket turn(MSG_MOVE_SET_FACING);
        turn << info;
        if (!ShowJumpMove(bot, MSG_MOVE_SET_FACING, info, JumpShowPolicy::MoveTurn))
            ai->QueuePacket(turn);
        TJ::SpinStepped(s.spin, now);
        TJ::Count(TJ::Counters().turnSteps);
    }

    // The jump landed: was the turn whole, and is the bot where and how it should be?
    void JudgeSpin(Player* bot, TJ::BurstState& s)
    {
        if (!s.spin.on)
            return;
        s.spin.on = false;
        if (!s.spin.done)
            TJ::Count(TJ::Counters().turnsUnfinished);
        float const dx = bot->GetPositionX() - s.spin.land.x, dy = bot->GetPositionY() - s.spin.land.y;
        if (dx * dx + dy * dy > 1.0f || std::cos(bot->GetOrientation() - s.spin.homeO) < 0.99f)
            TJ::Count(TJ::Counters().turnsOff);
    }

    // One straight-ahead check and jump. True when the bot jumped; else the next try
    // is one gap away, whatever the reason.
    bool TryJump(PlayerbotAI* ai, Player* bot, TJ::BurstState& s, uint32 now)
    {
        TJ::Config& c = TJ::Cfg();
        s.nextJumpAtMs = now + TJ::Pick(c.gapMinMs.load(std::memory_order_relaxed),
            c.gapMaxMs.load(std::memory_order_relaxed), urand(0, 0x7fffffff));
        std::vector<TJ::Point> pts = LiveRoute(bot);
        if (pts.empty() && s.pathSaved)
            pts = s.points;
        TrimPassed(bot, pts);
        if (pts.empty())
            return false;

        float const minAhead = TJ::MinAheadYd(s.mounted, JumpLengthYd(bot));
        float const bx = bot->GetPositionX(), by = bot->GetPositionY();
        bool straight = false;
        for (TJ::Point const& p : pts)
        {
            float const dx = p.x - bx, dy = p.y - by;
            if (dx * dx + dy * dy < minAhead * minAhead)
                continue; // a near point: look at the first one far enough ahead
            straight = TJ::StraightAhead(bot->GetOrientation(), dx, dy, minAhead);
            break;
        }
        if (!straight)
        {
            TJ::Count(TJ::Counters().cornerSkips);
            return false;
        }

        Action* jump = ai->GetAiObjectContext()->GetAction("jump");
        if (!jump)
            return false;
        // DoJump stops the bot (clears the spline), so the route is kept first.
        uint32 const mapId = bot->GetMapId();
        TJ::Point const from{bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ()};
        float const homeO = bot->GetOrientation();
        Event e("travel jump", "travel");
        if (!jump->Execute(e))
            return false;
        s.pathSaved = true;
        s.mapId = mapId;
        s.points.swap(pts);
        s.landAtMs = 0; // the next update hands over the new jump's landing time
        MaybeStartSpin(ai, bot, s, from, homeO, now);
        ++s.jumps;
        TJ::Count(TJ::Counters().jumps);
        return true;
    }

    // Re-launches the kept route from where the bot landed: no pathfinding.
    bool Resume(Player* bot, TJ::BurstState& s)
    {
        if (!s.pathSaved || s.points.empty() || s.mapId != bot->GetMapId())
            return false;
        TrimPassed(bot, s.points);
        Movement::PointsArray path;
        path.reserve(s.points.size() + 1);
        path.push_back(G3D::Vector3(bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ()));
        for (TJ::Point const& p : s.points)
            path.push_back(G3D::Vector3(p.x, p.y, p.z));
        if (path.size() < 2)
            return false;
        TJ::Point const& end = s.points.back();
        // Same pair the travel dispatch makes: a point generator (so "is a walk
        // in flight" still reads POINT_MOTION_TYPE) under the spline that moves.
        bot->GetMotionMaster()->MovePoint(s.mapId, end.x, end.y, end.z, MOVE_RUN_MODE);
        Movement::MoveSplineInit init(*bot, "TravelJumpResume");
        init.MovebyPath(path);
        init.SetWalk(false);
        init.Launch();
        return true;
    }

    uint32 TravelJumpRoll()
    {
        return urand(0, 0x7fffffff);
    }
}

bool TravelJumpTrigger::IsActive()
{
    TJ::Config& c = TJ::Cfg();
    if (!c.on.load(std::memory_order_relaxed))
        return false;
    if (!TJ::IsJumpy(bot->GetObjectGuid().GetRawValue(), c.sharePer10k.load(std::memory_order_relaxed)))
        return false;
    TJ::BurstState& s = State(ai);
    if (s.inBurst || ai->IsJumping())
        return false;
    uint32 const now = WorldTimer::getMSTime();
    if (!s.dueAfterMs)
        s.dueAfterMs = TJ::Pick(c.everyMinMs.load(std::memory_order_relaxed), c.everyMaxMs.load(std::memory_order_relaxed), TravelJumpRoll());
    return TJ::AdvanceClock(s, now, TJ::GateStop(Facts(ai, bot)) < 0);
}

bool RandomJumpUnlessTravelTrigger::IsActive()
{
    if (TJ::Cfg().on.load(std::memory_order_relaxed))
        return false;
    // Every eligible engine carries "rpg jump" now; the old 50% engine roll is this
    // stable per-bot share, so switch-off matches today's jump rate.
    if (!TJ::InRandomJumpShare(bot->GetObjectGuid().GetRawValue(), sPlayerbotAIConfig.jumpNoCombatChance))
        return false;
    return bot->IsInWorld() && ai->HasPlayerNearby() && !ai->IsJumping() && frand(0.0f, 1.0f) < sPlayerbotAIConfig.jumpRandomChance;
}

bool TravelJumpAction::Execute(Event& event)
{
    TJ::Config& c = TJ::Cfg();
    if (!c.on.load(std::memory_order_relaxed))
        return false;
    TJ::BurstState& s = State(ai);
    if (s.inBurst)
        return false;
    uint32 const now = WorldTimer::getMSTime();
    bool const mounted = bot->IsMounted();
    TJ::StartBurst(s, now, mounted, TJ::Pick(c.burstMinMs.load(std::memory_order_relaxed), c.burstMaxMs.load(std::memory_order_relaxed), TravelJumpRoll()));
    TJ::Count(mounted ? TJ::Counters().burstsMounted : TJ::Counters().burstsFoot);
    TryJump(ai, bot, s, now);
    SetDuration(100);
    return true;
}

namespace
{
    // One drive step of a running burst. False when the burst ended.
    bool DriveStep(PlayerbotAI* ai, Player* bot, TJ::BurstState& s, bool landedNow, uint32 landAtMs, uint32 now)
    {
        TJ::Config& c = TJ::Cfg();
        if (ai->IsJumping())
        {
            // airborne: the landing step lands it, at this time (0 when this same
            // update made the jump)
            s.landAtMs = landAtMs;
            SpinStep(ai, bot, s, now);
            return true;
        }
        s.landAtMs = 0;
        if (landedNow)
            JudgeSpin(bot, s);
        else if (s.spin.on)
        {
            // the jump ended without its landing step (teleport)
            TJ::Count(TJ::Counters().turnsCut);
            s.spin.on = false;
        }

        if (landedNow)
        {
            s.mounted = bot->IsMounted(); // it can have mounted up or been thrown off
            int const stop = TJ::LandingStop(Facts(ai, bot));
            if (stop >= 0)
            {
                TJ::Count(TJ::Counters().stops[stop]);
                // The player left: no more jumps, but the trip goes on along the same path.
                if (stop == TJ::StopNoPlayer && !Resume(bot, s))
                    TJ::Count(TJ::Counters().resumesFailed);
                TJ::EndBurst(s, now);
                return false;
            }
            bool const timeLeft = !TJ::Reached(now, s.burstEndMs);
            // Mounted chain: jump again on the landing itself, from the kept route.
            if (s.mounted && timeLeft && c.mountedChain.load(std::memory_order_relaxed) && TryJump(ai, bot, s, now))
            {
                TJ::Counters().landToNext.Add(now - landAtMs);
                return true;
            }
            if (Resume(bot, s))
                TJ::Counters().resumeGap.Add(now - landAtMs);
            else
                TJ::Count(TJ::Counters().resumesFailed);
            if (!timeLeft)
            {
                TJ::EndBurst(s, now);
                return false;
            }
            s.nextJumpAtMs = now + TJ::Pick(c.gapMinMs.load(std::memory_order_relaxed), c.gapMaxMs.load(std::memory_order_relaxed), TravelJumpRoll());
            return true;
        }

        int const stop = TJ::GateStop(Facts(ai, bot));
        if (stop >= 0)
        {
            TJ::Count(TJ::Counters().stops[stop]);
            TJ::EndBurst(s, now);
            return false;
        }
        if (TJ::Reached(now, s.burstEndMs))
        {
            TJ::EndBurst(s, now);
            return false;
        }
        if (TJ::Reached(now, s.nextJumpAtMs))
            TryJump(ai, bot, s, now);
        return true;
    }
}

int32 ai::TravelJumpDrive(PlayerbotAI* ai, bool landedNow, uint32 landAtMs)
{
    Player* bot = ai->GetBot();
    if (!bot)
        return -1;
    TJ::BurstState& s = State(ai);
    if (!s.inBurst)
        return -1;
    uint32 const now = WorldTimer::getMSTime();
    if (!DriveStep(ai, bot, s, landedNow, landAtMs, now))
        return 0; // ended: the engine thinks again at once
    // The burst drives the bot each UpdateAI; the engine waits it out (so the
    // travel action does not re-dispatch mid-burst). Never past the burst's end.
    return static_cast<int32>(std::max<uint32>(TJ::Until(now, s.burstEndMs), 100u));
}

void ai::TravelJumpBeforeLanding(PlayerbotAI* ai)
{
    if (!TJ::Cfg().on.load(std::memory_order_relaxed))
        return;
    Player* bot = ai->GetBot();
    if (!bot)
        return;
    TJ::Spin const& spin = State(ai).spin;
    if (!spin.on)
        return;
    bot->SetOrientation(spin.homeO);
    bot->m_movementInfo.fallTime = 0; // as after a jump without a turn
}

uint32 ai::TravelJumpTurnWaitMs(PlayerbotAI* ai, uint32 delayMs)
{
    TJ::Config& c = TJ::Cfg();
    if (!c.on.load(std::memory_order_relaxed))
        return delayMs;
    Player* bot = ai->GetBot();
    if (!bot || !TJ::IsJumpy(bot->GetObjectGuid().GetRawValue(), c.sharePer10k.load(std::memory_order_relaxed)))
        return delayMs;
    return TJ::TurnWaitMs(State(ai), WorldTimer::getMSTime(), ai->IsJumping(), delayMs);
}

void ai::TravelJumpReloadConfig()
{
    static char const* const kSuffixes[] = {"", "MountedChain", "JumpyShare", "BurstEveryMinSec", "BurstEveryMaxSec",
        "BurstMinMs", "BurstMaxMs", "GapMinMs", "GapMaxMs", "TurnShare"};
    static char const* const kDefaults[] = {"0", "0", "0.25", "60", "120", "3000", "5000", "100", "500", "0"};
    auto const entries = sPlayerbotAIConfig.FindConfigEntries("TravelJump");
    for (size_t i = 0; i < sizeof(kSuffixes) / sizeof(kSuffixes[0]); ++i)
    {
        std::string const full = std::string("AiPlayerbot.TravelJump") + kSuffixes[i];
        std::string value;
        for (auto const& e : entries)
            if (e.first == full)
                value = e.second;
        if (value.empty())
            value = sConfig.GetStringDefault(full.c_str(), kDefaults[i]);
        if (value.empty())
            value = kDefaults[i];
        TJ::ApplyKey(TJ::Cfg(), kSuffixes[i], value);
    }
}

void ai::JumpSearchReloadConfig()
{
    std::string const key = "AiPlayerbot.JumpSearchSpots";
    std::string value;
    for (auto const& e : sPlayerbotAIConfig.FindConfigEntries("JumpSearchSpots"))
        if (e.first == key)
            value = e.second;
    if (value.empty())
        value = sConfig.GetStringDefault(key.c_str(), "0");
    JumpSearchPolicy::Spots().store(JumpSearchPolicy::ParseSpots(value), std::memory_order_relaxed);
}

void ai::JumpShowReloadConfig()
{
    std::string const key = "AiPlayerbot.ShowJumpsToPlayers";
    std::string value;
    for (auto const& e : sPlayerbotAIConfig.FindConfigEntries("ShowJumpsToPlayers"))
        if (e.first == key)
            value = e.second;
    if (value.empty())
        value = sConfig.GetStringDefault(key.c_str(), "0");
    JumpShowPolicy::On().store(std::atoi(value.c_str()) > 0, std::memory_order_relaxed);
}

void TravelJumpNoteRepath(PlayerbotAI* ai)
{
    if (!ai || !TJ::Cfg().on.load(std::memory_order_relaxed))
        return;
    TJ::NoteRepath(TJ::Counters(), State(ai), WorldTimer::getMSTime());
}

void TravelJumpNoteStillJump(bool fight)
{
    if (TJ::Cfg().on.load(std::memory_order_relaxed))
        TJ::Count(fight ? TJ::Counters().fightJumps : TJ::Counters().idleJumps);
}
