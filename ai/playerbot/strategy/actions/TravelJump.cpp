// R7 J1 travel-jump bursts. See TravelJump.h and runtime/policy/movement/TravelJumpPolicy.h.
#include "playerbot/playerbot.h"
#include "TravelJump.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/ServerFacade.h"
#include "playerbot/JumpPolicy.h"
#include "Config/Config.h"
#include "../../../../runtime/policy/movement/IdleHopPolicy.h"
#include "../../../../runtime/policy/movement/JumpSearchPolicy.h"
#include "runtime/NearStay.h"
#include "Movement/MotionMaster.h"
#include "Movement/spline/MoveSplineInit.h"
#include "Movement/spline/MoveSpline.h"

using namespace ai;
namespace TJ = ai::TravelJumpPolicy;
namespace IH = ai::IdleHopPolicy;

namespace
{
    constexpr float kGravity = TJ::kGravityYd;

    TJ::BurstState& State(PlayerbotAI* ai)
    {
        return ai->GetAiObjectContext()->GetValue<TJ::BurstState&>("travel jump state")->Get();
    }

    IH::State& HopState(PlayerbotAI* ai)
    {
        return ai->GetAiObjectContext()->GetValue<IH::State&>("idle hop state")->Get();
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

    // The jump that just started gets one full turn in the air. from and homeO are the bot's own at take-off
    // (DoJump has moved it since). False when the jump is too short for one.
    bool StartTurn(PlayerbotAI* ai, Player* bot, TJ::Spin& spin, TJ::Point const& from, float homeO, uint32 now)
    {
        WorldPosition const land = ai->GetJumpDestination();
        MovementInfo::JumpInfo const& jump = bot->m_movementInfo.jump;
        spin.homeO = homeO;
        spin.dir = urand(0, 1) ? 1.0f : -1.0f;
        spin.from = from;
        spin.land = TJ::Point{land.getX(), land.getY(), land.getZ()};
        spin.cosA = jump.cosAngle;
        spin.sinA = jump.sinAngle;
        spin.hSpeed = jump.xyspeed;
        spin.vSpeed = -jump.zspeed;
        return TJ::StartSpin(spin, now);
    }

    // TravelJumpTurnShare
    void MaybeStartSpin(PlayerbotAI* ai, Player* bot, TJ::BurstState& s, TJ::Point const& from, float homeO, uint32 now)
    {
        s.spin.on = false;
        uint32 const share = TJ::Cfg().turnSharePer10k.load(std::memory_order_relaxed);
        if (share && urand(0, 9999) < share && StartTurn(ai, bot, s.spin, from, homeO, now))
            TJ::Count(TJ::Counters().turns);
    }

    // One step of the turn: a facing update with the place on the arc, as a player's
    // client sends it. Goes the same way as the jump and the landing, so the order holds.
    // True when it was sent. cut counts a turn whose jump another one replaced.
    bool SpinStep(PlayerbotAI* ai, Player* bot, TJ::Spin& spin, uint32 now, std::atomic<uint32_t>& cut)
    {
        if (!spin.on)
            return false;
        WorldPosition const land = ai->GetJumpDestination();
        if (land.getX() != spin.land.x || land.getY() != spin.land.y || !bot->m_movementInfo.HasMovementFlag(MOVEFLAG_JUMPING))
        {
            // Another jump took over (knockback).
            TJ::Count(cut);
            spin.on = false;
            bot->SetOrientation(spin.homeO);
            return false;
        }
        if (!TJ::SpinDue(spin, now))
            return false;
        uint32 const elapsed = now - spin.takeoffMs;
        TJ::Point const p = TJ::SpinPlace(spin, elapsed);
        MovementInfo info = bot->m_movementInfo;
        info.ChangePosition(p.x, p.y, p.z, TJ::SpinFacing(spin, elapsed));
        info.UpdateTime(now);
        info.fallTime = elapsed;
        WorldPacket turn(MSG_MOVE_SET_FACING);
        turn << info;
        if (!ShowJumpMove(bot, MSG_MOVE_SET_FACING, info, JumpShowPolicy::MoveTurn))
            ai->QueuePacket(turn);
        TJ::SpinStepped(spin, now);
        return true;
    }

    // The jump landed: was the turn whole, and is the bot where and how it should be?
    void JudgeSpin(Player* bot, TJ::Spin& spin, std::atomic<uint32_t>& unfinished, std::atomic<uint32_t>& off)
    {
        if (!spin.on)
            return;
        spin.on = false;
        if (!spin.done)
            TJ::Count(unfinished);
        float const dx = bot->GetPositionX() - spin.land.x, dy = bot->GetPositionY() - spin.land.y;
        if (dx * dx + dy * dy > 1.0f || std::cos(bot->GetOrientation() - spin.homeO) < 0.99f)
            TJ::Count(off);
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
            if (SpinStep(ai, bot, s.spin, now, TJ::Counters().turnsCut))
                TJ::Count(TJ::Counters().turnSteps);
            return true;
        }
        s.landAtMs = 0;
        if (landedNow)
            JudgeSpin(bot, s.spin, TJ::Counters().turnsUnfinished, TJ::Counters().turnsOff);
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
    Player* bot = ai->GetBot();
    if (!bot)
        return;
    TJ::Spin const* spin = nullptr;
    if (TJ::Cfg().on.load(std::memory_order_relaxed) && State(ai).spin.on)
        spin = &State(ai).spin;
    else if (IH::Cfg().used.load(std::memory_order_relaxed) && HopState(ai).spin.on)
        spin = &HopState(ai).spin;
    if (!spin)
        return;
    bot->SetOrientation(spin->homeO);
    bot->m_movementInfo.fallTime = 0; // as after a jump without a turn
}

void ai::JumpArcLand(PlayerbotAI* ai, uint32 landAtMs)
{
    namespace JA = JumpArcPolicy;
    Player* bot = ai->GetBot();
    if (!bot)
        return;
    JA::Arc& arc = ai->GetAiObjectContext()->GetValue<JA::Arc&>("jump arc state")->Get();
    if (!arc.on)
        return;
    arc.on = false;
    WorldPosition const land = ai->GetJumpDestination();
    if (arc.landAtMs != landAtMs || land.getX() != arc.land.x || land.getY() != arc.land.y || land.getZ() != arc.land.z || bot->GetTransport())
    {
        JA::Count(JA::Counters().replaced);
        return;
    }
    uint32 const mapId = bot->GetMapId();
    uint32 const elapsed = WorldTimer::getMSTime() - arc.takeoffMs;
    TJ::Point const at = JA::Carry(arc, elapsed, [&](TJ::Point const& from, TJ::Point& to)
    {
        float z = to.z + JA::kCarryStepUpYd;
        bot->UpdateAllowedPositionZ(to.x, to.y, z);
        to.z = z;
        float hitX = to.x, hitY = to.y, hitZ = to.z + 1.0f;
        return !WorldPosition(mapId, to.x, to.y, to.z).isInWater() &&
            !bot->GetMap()->GetLosHitPosition(from.x, from.y, from.z + 1.0f, hitX, hitY, hitZ, -0.5f);
    });
    JA::Landed(JA::Counters(), arc, elapsed, at);
    if (at.x == arc.land.x && at.y == arc.land.y)
        return;
    ai->SetJumpDestination(WorldPosition(mapId, at.x, at.y, at.z));
    if (State(ai).spin.on)
        State(ai).spin.land = at; // "landed off" asks for the place the bot was really put at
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

namespace
{
    IH::Facts HopFacts(PlayerbotAI* ai, Player* bot)
    {
        IH::Facts f;
        f.shown = JumpShowPolicy::On().load(std::memory_order_relaxed);
        f.combat = bot->IsInCombat() || ai->GetState() == BotState::BOT_STATE_COMBAT;
        f.mounted = bot->IsMounted();
        f.water = bot->IsInWater() || bot->IsUnderwater() || bot->IsSwimming();
        f.casting = bot->IsNonMeleeSpellCasted(false, false, true);
        f.seated = !bot->IsStandingUp();
        f.trading = bot->GetTradeData() != nullptr;
        f.duel = bot->m_duel != nullptr;
        // Only TravelJumpDrive ends a burst: one left over from before TravelJump went off is no movement.
        f.moving = sServerFacade.isMoving(bot) || ai->IsJumping() || bot->IsFalling() ||
            (TJ::Cfg().on.load(std::memory_order_relaxed) && State(ai).inBurst);
        f.held = !bot->IsAlive() || !bot->IsInWorld() || bot->GetTransport() || bot->IsTaxiFlying() ||
            (!f.moving && !ai->CanMove());
        f.playerNear = ai->HasPlayerNearby();
        return f;
    }

    // One hop on the spot, never without its turn: a jump too short for one is refused, and so is a low ceiling.
    bool Hop(PlayerbotAI* ai, Player* bot, IH::State& s, uint32 now)
    {
        Action* jump = ai->GetAiObjectContext()->GetAction("jump");
        if (!jump || TJ::AirMs(0.0f, 0.0f, sPlayerbotAIConfig.jumpVSpeed) < TJ::kSpinMinAirMs)
            return false;
        TJ::Point const from{bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ()};
        float const homeO = bot->GetOrientation();
        s.seen = s.turnSeen = false;
        s.takesOff = true;
        Event e("idle hop", "hop");
        bool const jumped = jump->Execute(e);
        s.takesOff = false;
        if (!jumped)
            return false;
        StartTurn(ai, bot, s.spin, from, homeO, now);
        IH::TookOff(s, now);
        return true;
    }
}

uint32 ai::IdleHopDrive(PlayerbotAI* ai, bool landedNow, uint32 landAtMs)
{
    Player* bot = ai->GetBot();
    if (!bot)
        return 0;
    IH::State& s = HopState(ai);
    IH::Stats& stats = IH::Counters();
    uint32 const now = WorldTimer::getMSTime();
    if (s.inAir)
    {
        if (ai->IsJumping())
        {
            s.landAtMs = landAtMs;
            SpinStep(ai, bot, s.spin, now, stats.cut);
            return std::max<uint32>(TJ::Until(now, s.landAtMs + 1), 100u);
        }
        s.inAir = false;
        if (landedNow)
            JudgeSpin(bot, s.spin, stats.unfinished, stats.off);
        else if (s.spin.on)
        {
            // the hop ended without its landing step (teleport)
            TJ::Count(stats.cut);
            s.spin.on = false;
        }
        if (s.seen && !s.turnSeen)
            TJ::Count(stats.seenNoTurn);
        return 0;
    }

    uint32 const share = IH::Cfg().sharePer10k.load(std::memory_order_relaxed);
    if (!share)
        return 0;
    uint32 const everyMs = IH::Cfg().everyMs.load(std::memory_order_relaxed);
    uint32 stayMs = 0, stop = 0;
    if (!TortoiseBots::NearStay::Service::Instance().AtStop(bot->GetGUIDLow(), now, stayMs, stop))
    {
        s.spotsSeen = 0; // no turns for a stop that is over
        return 0;
    }
    if (IH::Arrive(s, stayMs, stop, urand(0, 9999), urand(IH::kFirstMinMs, IH::kFirstMaxMs), now))
        TJ::Count(stats.stops);
    if (!IH::Wants(s, share, everyMs) || IH::WaitMs(s, everyMs, now))
        return 0;
    int const why = IH::Refuses(HopFacts(ai, bot));
    if (why >= 0 || !Hop(ai, bot, s, now))
    {
        TJ::Count(stats.refused[why >= 0 ? why : static_cast<int>(IH::Refused)]);
        IH::Refuse(s, now);
        return 0;
    }
    TJ::Count(stats.hops);
    if (s.hops == 1)
        TJ::Count(stats.stopsHop);
    return s.spin.airMs;
}

uint32 ai::IdleHopTurnWaitMs(PlayerbotAI* ai, uint32 delayMs)
{
    IH::Config& c = IH::Cfg();
    if (!c.used.load(std::memory_order_relaxed))
        return delayMs;
    return IH::TurnWaitMs(HopState(ai), c.sharePer10k.load(std::memory_order_relaxed),
        c.everyMs.load(std::memory_order_relaxed), WorldTimer::getMSTime(), ai->IsJumping(), delayMs);
}

void ai::IdleHopSeen(Player* bot, JumpShowPolicy::Move kind)
{
    if (!IH::Cfg().used.load(std::memory_order_relaxed))
        return;
    PlayerbotAI* ai = GET_PLAYERBOT_AI(bot);
    if (!ai)
        return;
    IH::State& s = HopState(ai);
    if (kind == JumpShowPolicy::MoveJump && s.takesOff)
    {
        s.seen = true;
        TJ::Count(IH::Counters().seenHops);
    }
    else if (kind == JumpShowPolicy::MoveTurn && s.inAir)
        s.turnSeen = true;
    else if (kind == JumpShowPolicy::MoveLand && s.inAir && s.spin.on)
        TJ::Count(IH::Counters().seenLandings);
}

void ai::IdleHopReloadConfig()
{
    std::string value[2];
    static char const* const kKeys[] = {"AiPlayerbot.LivingWaitJumpShare", "AiPlayerbot.LivingWaitJumpEverySec"};
    auto const entries = sPlayerbotAIConfig.FindConfigEntries("LivingWaitJump");
    for (int i = 0; i < 2; ++i)
    {
        for (auto const& e : entries)
            if (e.first == kKeys[i])
                value[i] = e.second;
        if (value[i].empty())
            value[i] = sConfig.GetStringDefault(kKeys[i], "0");
    }
    IH::Config& c = IH::Cfg();
    c.everyMs.store(IH::ParseEveryMs(value[1]), std::memory_order_relaxed);
    c.sharePer10k.store(IH::ParseShare(value[0]), std::memory_order_relaxed);
    if (c.sharePer10k.load(std::memory_order_relaxed))
        c.used.store(true, std::memory_order_relaxed);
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
