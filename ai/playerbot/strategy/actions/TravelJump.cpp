// R7 J1 travel-jump bursts. See TravelJump.h and runtime/policy/movement/TravelJumpPolicy.h.
#include "playerbot/playerbot.h"
#include "TravelJump.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/ServerFacade.h"
#include "playerbot/JumpPolicy.h"
#include "playerbot/TurnProfile.h"
#include "Config/Config.h"
#include "../../../../runtime/policy/movement/IdleHopPolicy.h"
#include "../../../../runtime/policy/movement/JumpSearchPolicy.h"
#include "runtime/NearStay.h"
#include "runtime/T4ParallelAudit.h"
#include "runtime/T5Audit.h"
#include "Movement/MotionMaster.h"
#include "Movement/spline/MoveSplineInit.h"
#include "Movement/spline/MoveSpline.h"
#if __has_include("Movement/spline/HiddenPath.h")
#include "Movement/spline/HiddenPath.h"
#define JUMP_RUN_CORE_HOOK 1 // an older core sends every path: ShowJumpRunStyle and ShowOnePathPerWalk stay 0 there
#endif

using namespace ai;
namespace TJ = ai::TravelJumpPolicy;
namespace IH = ai::IdleHopPolicy;
namespace JR = ai::JumpRunPolicy;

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

    JR::State& RunState(PlayerbotAI* ai)
    {
        return ai->GetAiObjectContext()->GetValue<JR::State&>("jump run state")->Get();
    }

    bool RunUsed()
    {
        return JR::Cfg().used.load(std::memory_order_relaxed);
    }

    // The style the next jump or landing gets.
    uint32 RunStyle()
    {
        return JumpShowPolicy::On().load(std::memory_order_relaxed) ? JR::Cfg().style.load(std::memory_order_relaxed) : 0;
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
    void TrimPassed(float bx, float by, std::vector<TJ::Point>& pts)
    {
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

    void TrimPassed(Player* bot, std::vector<TJ::Point>& pts)
    {
        TrimPassed(bot->GetPositionX(), bot->GetPositionY(), pts);
    }

    bool RunHidden(Player* bot, JR::State const& r)
    {
        return r.pathHidden && !bot->movespline->Finalized() && bot->movespline->GetId() == r.pathId;
    }

    // Where the bot is on its path by the clock, and the points after that. The server itself is up to one update further:
    // it moves a new path on by the whole update the path was launched in.
    bool OnPath(Player* bot, JR::State const& r, uint32 now, TJ::Point& at, std::vector<TJ::Point>& ahead)
    {
        Movement::MoveSpline const& ms = *bot->movespline;
        if (ms.Finalized() || ms.isCyclic() || ms.GetTransportGuid() || ms.GetId() != r.pathId)
            return false;
        auto const& spline = ms._Spline();
        int32 const passed = static_cast<int32>(now - r.pathMs), last = spline.last();
        int32 i = spline.first();
        while (i + 1 < last && spline.length(i + 1) <= passed)
            ++i;
        G3D::Vector3 const a = ms.GetPoint(i), b = ms.GetPoint(i + 1);
        int32 const legMs = spline.length(i + 1) - spline.length(i);
        float const part = legMs > 0 ? std::min(std::max(static_cast<float>(passed - spline.length(i)) / legMs, 0.0f), 1.0f) : 1.0f;
        at = {a.x + (b.x - a.x) * part, a.y + (b.y - a.y) * part, a.z + (b.z - a.z) * part};
        ahead.clear();
        for (int32 n = i + 1; n <= last; ++n)
        {
            G3D::Vector3 const p = ms.GetPoint(n);
            ahead.push_back({p.x, p.y, p.z});
        }
        return true;
    }

    // Where players have the bot while its path is held: it runs on from the landing, or stands there.
    JR::Place OnHold(Player* bot, JR::State const& r, uint32 now)
    {
        return JR::Along(r.route, r.runsOn ? bot->GetSpeed(MOVE_RUN) * static_cast<float>(now - r.landMs) / 1000.0f : 0.0f);
    }

    // Either of the two. False when neither runs: the bot's own place is right.
    bool TrueSpot(Player* bot, JR::State const& r, uint32 now, TJ::Point& at, std::vector<TJ::Point>& ahead)
    {
        if (!r.hold)
            return bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == POINT_MOTION_TYPE && OnPath(bot, r, now, at, ahead);
        JR::Place const p = OnHold(bot, r, now);
        at = p.at;
        ahead.assign(r.route.begin() + std::min(p.next, r.route.size()), r.route.end());
        return true;
    }

    bool HoldInPlace(Player* bot, JR::State const& r)
    {
        return !r.route.empty() && bot->IsInWorld() && !bot->IsBeingTeleported() && bot->GetMapId() == r.mapId && !bot->GetTransport() &&
            std::hypot(bot->GetPositionX() - r.route[0].x, bot->GetPositionY() - r.route[0].y) < 1.0f;
    }

    // The bot can still go on along its held path.
    bool HoldGood(PlayerbotAI* ai, Player* bot, JR::State const& r)
    {
        return HoldInPlace(bot, r) && bot->IsAlive() && !bot->IsInCombat() && ai->CanMove();
    }

    // Puts the bot where players have it. Counted like every move of a world turn without the core's hook.
    void PutAt(Player* bot, TJ::Point const& at)
    {
        if (TortoiseBots::T4::PhaseBot().tier && TortoiseBots::T4::ReportingPhase())
            TortoiseBots::T5::Relocs().Add(TortoiseBots::T5::Reloc::Jump, bot->GetPositionX(), bot->GetPositionY(), at.x, at.y);
        bot->Relocate(at.x, at.y, at.z);
    }

    // The held path does not go out. The bot stays where players have it by now.
    void DropHold(Player* bot, JR::State& r, uint32 now)
    {
        if (!r.hold)
            return;
        if (r.runsOn && HoldInPlace(bot, r))
            PutAt(bot, OnHold(bot, r, now).at);
        r.hold = false;
        JR::Count(JR::Counters().heldAway);
    }

    void LaunchRoute(Player* bot, std::vector<TJ::Point> const& route, char const* origin, bool hidden)
    {
        Movement::PointsArray path;
        path.reserve(route.size());
        for (TJ::Point const& p : route)
            path.push_back(G3D::Vector3(p.x, p.y, p.z));
        Movement::MoveSplineInit init(*bot, origin);
        init.MovebyPath(path);
        init.SetWalk(false);
        JumpRunHide const hide(hidden ? bot : nullptr);
        init.Launch();
    }

    // Resume's pair of a point generator and the kept route, with only the route for players, if anything.
    void LaunchKept(Player* bot, uint32 mapId, std::vector<TJ::Point> const& route, char const* origin, bool hidden)
    {
        {
            JumpRunHide const spare(bot, JumpRunHide::Spare);
            bot->GetMotionMaster()->MovePoint(mapId, route.back().x, route.back().y, route.back().z, MOVE_RUN_MODE);
        }
        LaunchRoute(bot, route, origin, hidden);
    }

    void NextPlace(Player* bot, JR::State& r, std::vector<TJ::Point> const& route, uint32 now)
    {
        r.nextPlaceMs = now + JR::NextPlaceMs(route, JR::Along(route, 0.0f), bot->GetSpeed(MOVE_RUN),
            JR::Cfg().heartbeatMs.load(std::memory_order_relaxed));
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

    // Makes the started turn one that lands turned, with its curve back onto the kept route. Else why not.
    int BigTurn(PlayerbotAI* ai, Player* bot, TJ::BurstState& s, TJ::Turn kind, float degPerSec)
    {
        if (RunStyle() != 2 || RunState(ai).style != 2)
            return TJ::DropRunStyle;
        if (s.mounted || bot->IsMounted())
            return TJ::DropMounted;
        if (s.spin.airMs < TJ::kBigMinAirMs)
            return TJ::DropShort;
        TJ::Point const land = s.spin.land;
        std::vector<TJ::Point> route = s.points;
        TrimPassed(land.x, land.y, route);
        route.insert(route.begin(), land);
        JR::Place const join = JR::Along(route, TJ::kJoinYd);
        float heading = 0.0f, bend = 0.0f;
        if (!TJ::CurveRoute(land, route, join.next, join.at, s.spin.homeO, heading, bend))
            return TJ::DropBend;
        auto const part = [] { return static_cast<float>(urand(0, 10000)) / 10000.0f; };
        float off = (TJ::kLandMinDeg + (TJ::kLandMaxDeg - TJ::kLandMinDeg) * part()) * TJ::kDeg;
        if (!(kind == TJ::TurnBack ? TJ::MakeBack(s.spin, part(), off, bend, degPerSec) : TJ::MakeTwirl(s.spin, part(), off, bend, degPerSec)))
            return TJ::DropShort;
        s.curveO = heading;
        s.curveOff = kind == TJ::TurnBack ? s.spin.dir * off : -s.spin.dir * off;
        std::vector<TJ::Point> curve = TJ::Curve(land, join.at, heading, s.curveOff);
        Map const* map = bot->FindMap();
        if (!map)
            return TJ::DropBlocked;
        float low = land.z, high = land.z;
        auto const walk = [&](TJ::Point from, TJ::Point* p, int count)
        {
            for (; count > 0; --count, ++p)
            {
                float x = p->x, y = p->y, z = p->z;
                if (!map->GetWalkHitPosition(nullptr, from.x, from.y, from.z, x, y, z, NAV_GROUND, 2.0f, false) ||
                    std::hypot(x - p->x, y - p->y) > 0.2f)
                    return false;
                p->z = z;
                low = std::min(low, z);
                high = std::max(high, z);
                from = *p;
            }
            return true;
        };
        if (!walk(land, curve.data(), TJ::kCurvePoints))
            return TJ::DropBlocked;
        s.curve.assign(1, land);
        s.curve.insert(s.curve.end(), curve.begin(), curve.end());
        s.curve.insert(s.curve.end(), route.begin() + std::min(join.next, route.size()), route.end());
        // The same for the latest landing that still gets a curve. What lies in between is free then too, or nearly so.
        TJ::Point last{land.x + TJ::kCurveLateYd * std::cos(heading), land.y + TJ::kCurveLateYd * std::sin(heading), land.z};
        if (!walk(land, &last, 1) || !TJ::LandOnCurve(s.curve, heading, s.curveOff, last, curve) || !walk(last, curve.data(), TJ::kCurvePoints))
            return TJ::DropBlocked;
        return high - low >= TJ::kCurveUpYd ? TJ::DropHeight : -1;
    }

    // TravelJumpTurnStyle 1
    void MixTurn(PlayerbotAI* ai, Player* bot, TJ::BurstState& s, TJ::Point const& from, float homeO, uint32 now)
    {
        TJ::Config const& c = TJ::Cfg();
        TJ::Stats& stats = TJ::Counters();
        TJ::Turn kind = TJ::PickTurn(c, urand(0, 0x7fffffff));
        float const last = s.spin.airMs ? s.spin.dir : 0.0f; // 0: its first turn, any way
        if (kind != TJ::TurnNone && !StartTurn(ai, bot, s.spin, from, homeO, now))
        {
            kind = TJ::TurnNone; // too short a jump
            if (last != 0.0f)
                s.spin.dir = last;
        }
        if (kind == TJ::TurnNone)
        {
            TJ::Count(stats.kinds[kind]);
            return;
        }
        if (last != 0.0f)
            s.spin.dir = TJ::NextDir(last, c.otherWayPer10k.load(std::memory_order_relaxed), urand(0, 9999));
        float const degPerSec = static_cast<float>(c.maxDegPerSec.load(std::memory_order_relaxed));
        if (kind != TJ::TurnSmall)
        {
            int const why = BigTurn(ai, bot, s, kind, degPerSec);
            if (why >= 0)
            {
                TJ::Count(stats.drops[why]);
                kind = TJ::TurnSmall;
                s.spin.turned = false;
            }
        }
        TJ::Count(stats.kinds[kind]);
        if (kind == TJ::TurnSmall)
            TJ::MakeSmall(s.spin, static_cast<float>(urand(0, 10000)) / 10000.0f,
                static_cast<float>(c.smallMaxDeg.load(std::memory_order_relaxed)), degPerSec);
        TJ::Count(stats.turns);
    }

    // TravelJumpTurnShare
    void MaybeStartSpin(PlayerbotAI* ai, Player* bot, TJ::BurstState& s, TJ::Point const& from, float homeO, uint32 now)
    {
        s.spin.on = false;
        if (TJ::Cfg().turnStyle.load(std::memory_order_relaxed))
        {
            MixTurn(ai, bot, s, from, homeO, now);
            return;
        }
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
        if (!TJ::Whole(spin))
            TJ::Count(unfinished);
        if (spin.turned && !spin.curved)
            TJ::Count(TJ::Counters().curvesLost);
        float const dx = bot->GetPositionX() - spin.land.x, dy = bot->GetPositionY() - spin.land.y;
        if (dx * dx + dy * dy > 1.0f || std::cos(bot->GetOrientation() - spin.homeO) < 0.99f)
            TJ::Count(off);
    }

    // One straight-ahead check and jump. True when the bot jumped; else the next try
    // is one gap away, whatever the reason. onLanding: players got the landing in this same update.
    bool TryJump(PlayerbotAI* ai, Player* bot, TJ::BurstState& s, uint32 now, bool onLanding = false)
    {
        // Turn profile: refused tries and jumps on separate lines; the last line before "return true" renames it.
        static uint16_t profRefused = 0, profJumped = 0;
        turnprof::SectionScope profTry(profRefused, "travel jump refused");
        TJ::Config& c = TJ::Cfg();
        s.nextJumpAtMs = now + TJ::Pick(c.gapMinMs.load(std::memory_order_relaxed),
            c.gapMaxMs.load(std::memory_order_relaxed), urand(0, 0x7fffffff));
        // Styles 1 and 2 take off from where players have the bot, not from where the server is already.
        JR::State* const run = RunStyle() ? &RunState(ai) : nullptr;
        std::vector<TJ::Point> pts;
        TJ::Point spot{bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ()};
        bool const moved = run && TrueSpot(bot, *run, now, spot, pts);
        if (!moved)
        {
            pts = LiveRoute(bot);
            if (pts.empty() && s.pathSaved)
                pts = s.points;
            TrimPassed(bot, pts);
        }
        if (pts.empty())
            return false;

        TJ::Point const was{bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ()};
        float const wasO = bot->GetOrientation();
        float homeO = wasO;
        // ShowJumpLeadMs: the jump goes out now and takes off a little later, from the spot players see the bot run to.
        uint32 const lead = run && RunStyle() == 2 ? JR::Cfg().leadMs.load(std::memory_order_relaxed) : 0;
        if (run)
            run->leadMs = 0;
        if (lead)
        {
            std::vector<TJ::Point> route{spot};
            route.insert(route.end(), pts.begin(), pts.end());
            JR::Place p;
            if (!JR::LeadSpot(route, bot->GetSpeed(MOVE_RUN) * lead / 1000.0f, p))
            {
                TJ::Count(TJ::Counters().cornerSkips);
                return false;
            }
            run->leadTold = onLanding && run->landed && run->clientRuns;
            run->leadFromMs = run->leadTold ? run->landMs : now;
            run->leadFrom = spot;
            pts.assign(route.begin() + p.next, route.end());
            spot = p.at;
            homeO = p.facing;
        }

        float const minAhead = TJ::MinAheadYd(s.mounted, JumpLengthYd(bot));
        float const bx = spot.x, by = spot.y;
        bool straight = false;
        for (TJ::Point const& p : pts)
        {
            float const dx = p.x - bx, dy = p.y - by;
            if (dx * dx + dy * dy < minAhead * minAhead)
                continue; // a near point: look at the first one far enough ahead
            straight = TJ::StraightAhead(homeO, dx, dy, minAhead);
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
        TJ::Point const from = spot;
        if (moved || lead)
            PutAt(bot, spot);
        if (lead)
        {
            bot->SetOrientation(homeO);
            run->leadMs = lead;
        }
        if (run)
        {
            run->style = RunStyle();
            run->takeOff = true;
        }
        Event e("travel jump", "travel");
        bool const jumped = jump->Execute(e);
        if (run)
            run->takeOff = false;
        if (!jumped)
        {
            if (moved || lead)
                PutAt(bot, was);
            if (lead)
                bot->SetOrientation(wasO);
            return false;
        }
        if (run)
            JR::Count(JR::Counters().takeOffs);
        s.pathSaved = true;
        s.mapId = mapId;
        s.points.swap(pts);
        s.landAtMs = 0; // the next update hands over the new jump's landing time
        MaybeStartSpin(ai, bot, s, from, homeO, lead ? run->leadFromMs + lead : now);
        ++s.jumps;
        TJ::Count(TJ::Counters().jumps);
        profTry.Rename(profJumped, "travel jump jumped");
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

    // The trip goes on after a landing: Resume in style 0. Style 1 holds the path back, style 2 runs it hidden.
    bool GoOn(PlayerbotAI* ai, Player* bot, TJ::BurstState& s, uint32 landAtMs, uint32 now)
    {
        JR::State* const r = RunUsed() ? &RunState(ai) : nullptr;
        if (!r || !r->style)
        {
            if (!Resume(bot, s))
                return false;
            TJ::Counters().resumeGap.Add(now - landAtMs);
            return true;
        }
        if (!s.pathSaved || s.points.empty() || s.mapId != bot->GetMapId())
            return false;
        TrimPassed(bot, s.points);
        std::vector<TJ::Point> route{{bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ()}};
        route.insert(route.end(), s.points.begin(), s.points.end());
        if (r->style == 2 && r->runsOn)
        {
            LaunchKept(bot, s.mapId, route, "TravelJumpRun", true);
            TJ::Counters().resumeGap.Add(now - landAtMs);
        }
        else
        {
            r->hold = true;
            r->mapId = s.mapId;
            r->holdLandAtMs = landAtMs;
            r->route = route;
            JR::Count(JR::Counters().held);
        }
        NextPlace(bot, *r, route, now);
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
            if (s.mounted && timeLeft && c.mountedChain.load(std::memory_order_relaxed) && TryJump(ai, bot, s, now, true))
            {
                TJ::Counters().landToNext.Add(now - landAtMs);
                return true;
            }
            if (!GoOn(ai, bot, s, landAtMs, now))
                TJ::Count(TJ::Counters().resumesFailed);
            // A held path keeps the burst until it is out, else the engine would send one of its own.
            if (!timeLeft && !(RunUsed() && RunState(ai).hold))
            {
                TJ::EndBurst(s, now);
                return false;
            }
            s.nextJumpAtMs = now + TJ::Pick(c.gapMinMs.load(std::memory_order_relaxed), c.gapMaxMs.load(std::memory_order_relaxed), TravelJumpRoll());
            return true;
        }

        if (RunUsed() && RunState(ai).hold)
        {
            // The bot waits for its path: not moving is no reason to stop here.
            int const why = TJ::LandingStop(Facts(ai, bot));
            if (why >= 0 && why != TJ::StopNoPlayer)
            {
                TJ::Count(TJ::Counters().stops[why]);
                DropHold(bot, RunState(ai), now);
                TJ::EndBurst(s, now);
                return false;
            }
            if (why < 0 && !TJ::Reached(now, s.burstEndMs) && TJ::Reached(now, s.nextJumpAtMs))
                TryJump(ai, bot, s, now);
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

namespace
{
    struct HideScope
    {
        Unit const* unit = nullptr;
        JumpRunHide::What what = JumpRunHide::Run;
    };
    thread_local HideScope t_hide; // T4: each thread its own

    // Tells players that the bot stands, where they have it. The server is up to one update further on a path (it moves a new
    // one on by the whole update it was launched in): a stop there made the bot dash to it. It is put back to the same spot.
    // False when players could not be told: on a ship, being teleported, ShowJumpsToPlayers off.
    bool TellStop(PlayerbotAI* ai, Player* bot, JR::State& r, uint32 now)
    {
        MovementInfo info = bot->m_movementInfo;
        info.SetMovementFlags(MOVEFLAG_NONE);
        info.jump = MovementInfo::JumpInfo();
        bool back = false;
        TJ::Point at;
        if (RunHidden(bot, r)) // over by the clock, the server has not moved it there yet
        {
            G3D::Vector3 const end = bot->movespline->FinalDestination();
            info.ChangePosition(end.x, end.y, end.z, bot->GetOrientation());
        }
        else
        {
            TJ::Point const server{bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ()};
            if (r.clientRuns && !ai->IsJumping() && bot->IsAlive() && !bot->GetTransport() &&
                JR::StopAhead(r.toldAt, r.toldFacing, static_cast<int32>(now - r.toldMs), r.toldSpeed, server, at))
            {
                bot->UpdateAllowedPositionZ(at.x, at.y, at.z);
                back = std::fabs(at.z - server.z) < JR::kStopFloorYd;
                if (back)
                    info.ChangePosition(at.x, at.y, at.z, bot->GetOrientation());
            }
        }
        ShowJumpMove(bot, MSG_MOVE_STOP, info, JumpShowPolicy::MoveStop);
        if (r.clientRuns)
            return false;
        if (back)
        {
            PutAt(bot, at);
            JR::Count(JR::Counters().movedBack);
        }
        JR::Count(JR::Counters().stops);
        return true;
    }

#ifdef JUMP_RUN_CORE_HOOK
    // The core asks before players get a path or a stop (HiddenPath.h). Notes every path of a bot, hides those in a
    // JumpRunHide, and takes any other one as the end of a hidden run or a held path.
    bool HidePath(Unit const& unit, char const* origin, Movement::PathPart part)
    {
        if (!unit.IsPlayer())
            return false;
        PlayerbotAI* ai = GET_PLAYERBOT_AI(static_cast<Player*>(const_cast<Unit*>(&unit)));
        if (!ai)
            return false;
        JR::State& r = RunState(ai);
        JR::Stats& stats = JR::Counters();
        uint32 const now = WorldTimer::getMSTime();
        bool const walk = t_hide.what == JumpRunHide::Walk;
        bool const hide = t_hide.unit == &unit && (walk ? part == Movement::PathPart::Path : part != Movement::PathPart::Rest);
        if (part != Movement::PathPart::Rest)
        {
            r.pathId = unit.movespline->GetId();
            r.pathMs = now;
            r.pathHidden = hide && part == Movement::PathPart::Path;
            r.pathEndMs = r.pathHidden ? now + static_cast<uint32>(std::max(unit.movespline->Duration(), 0)) : 0;
        }
        if (hide)
        {
            JR::Count(walk ? WalkPathPolicy::Counters().hidden : t_hide.what == JumpRunHide::Spare ? stats.spare : part == Movement::PathPart::Stop ? stats.hiddenStops : stats.hidden);
            return true;
        }
        // Something ends the run: the core's stop would say where the server is.
        if (part == Movement::PathPart::Stop && r.clientRuns && !r.hold && !ai->IsJumping() &&
            TellStop(ai, static_cast<Player*>(const_cast<Unit*>(&unit)), r, now))
            return true;
        r.clientRuns = false;
        if (r.hold)
        {
            r.hold = false;
            JR::Count(stats.heldAway);
        }
        if (r.style && r.landed && now - r.landMs < JR::Cfg().holdMs.load(std::memory_order_relaxed))
            JR::Soon(stats, origin);
        return false;
    }
#endif

    JR::Do AskRun(PlayerbotAI* ai, Player* bot, JR::State const& r, uint32 now, uint32& waitMs)
    {
        JR::Facts f;
        f.airborne = ai->IsJumping();
        f.sendable = bot->IsInWorld() && !bot->IsBeingTeleported();
        f.holdGood = r.hold && HoldGood(ai, bot, r);
        f.hiddenRun = RunHidden(bot, r);
        f.atEnd = f.hiddenRun && now - r.pathMs >= static_cast<uint32>(std::max(bot->movespline->Duration(), 0));
        f.arriving = r.pathEndMs && bot->movespline->Finalized() && bot->movespline->GetId() == r.pathId && !JR::Reached(now, r.pathEndMs);
        f.keepHidden = f.hiddenRun && r.style == 2 && RunStyle() == 2 && !bot->GetTransport() &&
            TJ::Cfg().on.load(std::memory_order_relaxed) && State(ai).inBurst;
        return JR::Next(r, f, now, JR::Cfg().holdMs.load(std::memory_order_relaxed), waitMs);
    }

    // The place of the bot on a path players did not get, as its own client would send it.
    void SendPlace(Player* bot, JR::State& r, uint32 now)
    {
        TJ::Point at;
        std::vector<TJ::Point> route;
        if (!TrueSpot(bot, r, now, at, route))
        {
            r.nextPlaceMs = now + JR::kMinPlaceMs;
            return;
        }
        route.insert(route.begin(), at);
        JR::Place const p = JR::Along(route, 0.0f);
        MovementInfo info = bot->m_movementInfo;
        info.SetMovementFlags(MOVEFLAG_FORWARD);
        info.jump = MovementInfo::JumpInfo();
        info.ChangePosition(at.x, at.y, at.z, p.faces ? p.facing : bot->GetOrientation());
        ShowJumpMove(bot, MSG_MOVE_HEARTBEAT, info, JumpShowPolicy::MovePlace);
        JR::Count(JR::Counters().places);
        NextPlace(bot, r, route, now);
    }

    // Nothing else told players that the bot does not run any more.
    void SendStop(PlayerbotAI* ai, Player* bot, JR::State& r)
    {
        if (TellStop(ai, bot, r, WorldTimer::getMSTime()))
            return;
        bot->StopMoving(true);
        r.clientRuns = false;
        JR::Count(JR::Counters().stops);
    }
}

ai::JumpRunHide::JumpRunHide(Unit const* unit, What what) : before(t_hide.unit), whatBefore(t_hide.what)
{
    t_hide = {unit, what};
}

ai::JumpRunHide::~JumpRunHide()
{
    t_hide = {before, whatBefore};
}

bool ai::JumpRunLanding(PlayerbotAI* ai)
{
    if (!RunUsed())
        return false;
    Player* bot = ai->GetBot();
    JR::State& r = RunState(ai);
    TJ::BurstState& s = State(ai);
    r.style = 0;
    r.announced = false;
    r.runsOn = r.landed = r.hold = false;
    if (!RunStyle() || !TJ::Cfg().on.load(std::memory_order_relaxed) || !s.inBurst || TJ::LandingStop(Facts(ai, bot)) >= 0)
        return false; // it stays, or nobody is there: as style 0
    r.style = RunStyle();
    r.landed = true;
    r.landMs = WorldTimer::getMSTime();
    JR::Count(JR::Counters().landings);
    if (!s.pathSaved || s.points.empty() || s.mapId != bot->GetMapId() || bot->HasUnitState(UNIT_STAT_CAN_NOT_MOVE))
        return false;
    // A turned landing, on time or a little late: the curve leads back onto the route, its first piece the way the bot faces.
    if (s.spin.on && s.spin.turned && r.style == 2 && !bot->IsMounted())
        s.spin.curved = TJ::LandOnCurve(s.curve, s.curveO, s.curveOff, {bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ()}, s.points);
    TrimPassed(bot, s.points);
    std::vector<TJ::Point> route{{bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ()}};
    route.insert(route.end(), s.points.begin(), s.points.end());
    JR::Place const p = JR::Along(route, 0.0f);
    // Not when the trip is over before the path would go out: the client would run past its end.
    float const holdYd = bot->GetSpeed(MOVE_RUN) * JR::Cfg().holdMs.load(std::memory_order_relaxed) / 1000.0f;
    if (!p.faces || JR::Length(route) < holdYd + 1.0f)
        return false;
    r.runsOn = true;
    bot->SetOrientation(p.facing);
    if (s.spin.on)
        s.spin.homeO = p.facing; // "landed off" asks for the way it was really put
    JR::Count(JR::Counters().runOn);
    return true;
}

bool ai::JumpRunTakesOff(PlayerbotAI* ai)
{
    if (!RunUsed())
        return false;
    JR::State& r = RunState(ai);
    if (!r.takeOff)
        r.style = 0; // any other jump looks as before
    return r.takeOff;
}

uint32 ai::JumpRunAnnounce(PlayerbotAI* ai)
{
    if (!RunUsed())
        return 0;
    Player* bot = ai->GetBot();
    JR::State& r = RunState(ai);
    if (!r.leadMs)
        return 0;
    if (!r.leadTold)
    {
        // Without it a client that sees the bot for the first time, or on a path, would play the jump at once.
        MovementInfo info = bot->m_movementInfo;
        info.SetMovementFlags(MOVEFLAG_FORWARD);
        info.jump = MovementInfo::JumpInfo();
        info.ChangePosition(r.leadFrom.x, r.leadFrom.y, r.leadFrom.z, bot->GetOrientation());
        ShowJumpMove(bot, MSG_MOVE_HEARTBEAT, info, JumpShowPolicy::MovePlace, r.leadFromMs);
        JR::Count(JR::Counters().places);
    }
    r.announced = true;
    JR::Count(JR::Counters().announced);
    uint32 const takeOffMs = r.leadFromMs + r.leadMs;
    if (JR::Cfg().placeAgain.load(std::memory_order_relaxed))
    {
        // The spot the jump starts from, as the jump packet will say it, but running and not in the air.
        MovementInfo info = bot->m_movementInfo;
        info.SetMovementFlags(MOVEFLAG_FORWARD);
        info.jump = MovementInfo::JumpInfo();
        ShowJumpMove(bot, MSG_MOVE_HEARTBEAT, info, JumpShowPolicy::MovePlace, takeOffMs - 1);
        JR::Count(JR::Counters().placedAgain);
    }
    return takeOffMs;
}

void ai::JumpRunDrive(PlayerbotAI* ai)
{
    Player* bot = ai->GetBot();
    if (!bot)
        return;
    JR::State& r = RunState(ai);
    if (r.announced && !ai->IsJumping())
    {
        r.announced = false; // it ended without its landing
        JR::Count(JR::Counters().cancelled);
    }
    if (!r.hold && !r.clientRuns && !r.pathHidden)
        return;
    uint32 const now = WorldTimer::getMSTime();
    if (r.pathHidden && !RunHidden(bot, r))
        r.pathHidden = false; // it arrived, or something ended it without a word to the players
    if (r.hold && !ai->IsJumping() && !HoldGood(ai, bot, r))
        DropHold(bot, r, now);
    uint32 wait = 0;
    switch (AskRun(ai, bot, r, now, wait))
    {
        case JR::Do::Resume:
        case JR::Do::ShowPath:
        {
            bool const held = r.hold;
            TJ::Point at;
            std::vector<TJ::Point> route;
            bool const known = TrueSpot(bot, r, now, at, route);
            r.hold = false;
            if (!held && (!known || bot->GetTransport()))
            {
                bot->StopMoving(true); // no path to show: the core's own stop ends both sides
                break;
            }
            if (route.empty())
            {
                if (held)
                    PutAt(bot, at); // the stop says where it stands: not back at the landing
                if (r.clientRuns)
                    SendStop(ai, bot, r);
                break;
            }
            route.insert(route.begin(), at);
            if (!held)
                bot->movespline->_Interrupt(); // else the new path starts where the server is
            PutAt(bot, at);
            if (held)
            {
                TJ::Counters().resumeGap.Add(now - r.holdLandAtMs);
                LaunchKept(bot, r.mapId, route, "TravelJumpResume", false);
            }
            else
            {
                JR::Count(JR::Counters().shown);
                LaunchRoute(bot, route, "TravelJumpShow", false);
            }
            break;
        }
        case JR::Do::SendPlace:
            SendPlace(bot, r, now);
            break;
        case JR::Do::SendStop:
            SendStop(ai, bot, r);
            break;
        case JR::Do::Nothing:
            break;
    }
}

uint32 ai::JumpRunTurnWaitMs(PlayerbotAI* ai, uint32 delayMs)
{
    if (!RunUsed())
        return delayMs;
    Player* bot = ai->GetBot();
    if (!bot)
        return delayMs;
    JR::State const& r = RunState(ai);
    if (!r.hold && !r.clientRuns && !r.pathHidden)
        return delayMs;
    uint32 wait = 0;
    if (AskRun(ai, bot, r, WorldTimer::getMSTime(), wait) != JR::Do::Nothing)
        wait = TJ::kTurnPollMs;
    return wait ? std::min(delayMs, wait) : delayMs;
}

void ai::JumpRunStopped(PlayerbotAI* ai)
{
    if (!RunUsed())
        return;
    Player* bot = ai->GetBot();
    JR::State& r = RunState(ai);
    if (!r.hold)
        return;
    if (r.takeOff)
    {
        r.hold = false; // the next jump goes from here, TryJump has put the bot there
        JR::Count(JR::Counters().heldAway);
        return;
    }
    DropHold(bot, r, WorldTimer::getMSTime());
    if (r.clientRuns && !ai->IsJumping() && !bot->IsBeingTeleported())
        SendStop(ai, bot, r);
}

bool ai::JumpRunHidden(Player* bot)
{
    if (!RunUsed())
        return false;
    PlayerbotAI* ai = GET_PLAYERBOT_AI(bot);
    return ai && RunHidden(bot, RunState(ai));
}

void ai::JumpRunTold(Player* bot, MovementInfo const& info)
{
    if (!RunUsed())
        return;
    if (PlayerbotAI* ai = GET_PLAYERBOT_AI(bot))
    {
        JR::State& r = RunState(ai);
        r.clientRuns = info.HasMovementFlag(MOVEFLAG_FORWARD) && r.style;
        r.toldAt = {info.pos.x, info.pos.y, info.pos.z};
        r.toldFacing = info.pos.o;
        r.toldSpeed = bot->GetSpeed(MOVE_RUN);
        r.toldMs = info.stime;
    }
}

void ai::JumpRunReloadConfig()
{
    static char const* const kKeys[] = {"AiPlayerbot.ShowJumpRunStyle", "AiPlayerbot.ShowJumpPathHoldMs",
        "AiPlayerbot.ShowJumpHeartbeatMs", "AiPlayerbot.ShowJumpLeadMs", "AiPlayerbot.ShowJumpPlaceAgain"};
    std::string value[5];
    auto const entries = sPlayerbotAIConfig.FindConfigEntries("ShowJump");
    for (int i = 0; i < 5; ++i)
    {
        for (auto const& e : entries)
            if (e.first == kKeys[i])
                value[i] = e.second;
        if (value[i].empty())
            value[i] = sConfig.GetStringDefault(kKeys[i], "");
    }
#ifdef JUMP_RUN_CORE_HOOK
    JR::Apply(JR::Cfg(), value[0], value[1], value[2], value[3], value[4]);
    if (RunUsed())
        Movement::HidePathHook().store(&HidePath, std::memory_order_release);
#endif
}

void ai::WalkPathReloadConfig()
{
#ifdef JUMP_RUN_CORE_HOOK
    std::string value;
    for (auto const& e : sPlayerbotAIConfig.FindConfigEntries("ShowOnePathPerWalk"))
        if (e.first == "AiPlayerbot.ShowOnePathPerWalk")
            value = e.second;
    if (value.empty())
        value = sConfig.GetStringDefault("AiPlayerbot.ShowOnePathPerWalk", "");
    bool const on = std::atoi(value.c_str()) > 0;
    if (on) // before the switch: a path asked to be hidden is hidden
        Movement::HidePathHook().store(&HidePath, std::memory_order_release);
    WalkPathPolicy::On().store(on, std::memory_order_release);
#endif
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
        "BurstMinMs", "BurstMaxMs", "GapMinMs", "GapMaxMs", "TurnShare", "TurnStyle", "TurnNoneShare", "TurnSmallShare",
        "TurnSmallMaxDeg", "TurnMaxDegPerSec", "TurnOtherWayShare", "TurnBackShare", "TurnTwirlShare"};
    static char const* const kDefaults[] = {"0", "0", "0.25", "60", "120", "3000", "5000", "100", "500", "0",
        "0", "0.3", "0.5", "60", "400", "0.7", "0.1", "0.1"};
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
