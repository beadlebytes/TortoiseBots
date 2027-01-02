#pragma once
// R7 J1 travel-jump bursts (AiPlayerbot.TravelJump, default 0).
//
//   trigger "travel jump"  - a jumpy bot that has run 60-120 s near a player with
//                            the gate open starts a burst (RpgJumpStrategy, non-combat)
//   action  "travel jump"  - starts the burst and makes its first jump
//   TravelJumpDrive        - PlayerbotAI::UpdateAI, right after the landing step:
//                            resumes the travel path on landing (no new pathfind),
//                            jumps again after a 100-500 ms run gap (or on the landing
//                            itself when mounted under TravelJumpMountedChain), ends
//                            the burst on time or when the gate closes
//
// The pure rules and the TRAVELJUMP minute counters: runtime/policy/movement/TravelJumpPolicy.h.
#include "playerbot/strategy/Action.h"
#include "playerbot/strategy/Trigger.h"
#include "playerbot/strategy/Value.h"
#include "../../../../runtime/policy/movement/IdleHopPolicy.h"
#include "../../../../runtime/policy/movement/JumpArcPolicy.h"
#include "../../../../runtime/policy/movement/JumpRunPolicy.h"
#include "../../../../runtime/policy/movement/JumpShowPolicy.h"
#include "../../../../runtime/policy/movement/WalkPathPolicy.h"
#include "../../../../runtime/policy/movement/TravelJumpPolicy.h"

class MovementInfo;
class Player;
class PlayerbotAI;
class Unit;

namespace ai
{
    // The bot's own burst state (never shared: mode 2 runs turns on several threads).
    class TravelJumpStateValue : public ManualSetValue<TravelJumpPolicy::BurstState&>
    {
    public:
        TravelJumpStateValue(PlayerbotAI* ai) : ManualSetValue<TravelJumpPolicy::BurstState&>(ai, data, "travel jump state") {}
    private:
        TravelJumpPolicy::BurstState data;
    };

    // The bot's own hops while it waits (AiPlayerbot.LivingWaitJumpShare), not shared either.
    class IdleHopStateValue : public ManualSetValue<IdleHopPolicy::State&>
    {
    public:
        IdleHopStateValue(PlayerbotAI* ai) : ManualSetValue<IdleHopPolicy::State&>(ai, data, "idle hop state") {}
    private:
        IdleHopPolicy::State data;
    };

    // The arc of the running jump in the air that players see (runtime/policy/movement/JumpArcPolicy.h).
    class JumpArcStateValue : public ManualSetValue<JumpArcPolicy::Arc&>
    {
    public:
        JumpArcStateValue(PlayerbotAI* ai) : ManualSetValue<JumpArcPolicy::Arc&>(ai, data, "jump arc state") {}
    private:
        JumpArcPolicy::Arc data;
    };

    // What players were told about the bot's run between two jumps (runtime/policy/movement/JumpRunPolicy.h).
    class JumpRunStateValue : public ManualSetValue<JumpRunPolicy::State&>
    {
    public:
        JumpRunStateValue(PlayerbotAI* ai) : ManualSetValue<JumpRunPolicy::State&>(ai, data, "jump run state") {}
    private:
        JumpRunPolicy::State data;
    };

    class TravelJumpTrigger : public Trigger
    {
    public:
        TravelJumpTrigger(PlayerbotAI* ai) : Trigger(ai, "travel jump", 1) {}
        bool IsActive() override;
    };

    // "random jump" for the non-combat engine: quiet while TravelJump is on, so a
    // bot jumps out of combat only while it travels. Combat and reaction keep the
    // plain "random jump".
    class RandomJumpUnlessTravelTrigger : public Trigger
    {
    public:
        RandomJumpUnlessTravelTrigger(PlayerbotAI* ai) : Trigger(ai, "random jump unless travel", 2) {}
        bool IsActive() override;
    };

    class TravelJumpAction : public Action
    {
    public:
        TravelJumpAction(PlayerbotAI* ai) : Action(ai, "travel jump") {}
        bool Execute(Event& event) override;
    };

    // UpdateAI hook (TravelJump on only), run every UpdateAI call. landedNow: the
    // landing step just landed a normal jump; landAtMs: the jump time it landed.
    // Returns the engine delay to set: the burst's time left while one runs (the
    // engine waits it out), 0 when it just ended, -1 when none runs (leave it).
    // That delay holds the engine only: TravelJumpTurnWaitMs sets the next turn.
    int32 TravelJumpDrive(PlayerbotAI* ai, bool landedNow, uint32 landAtMs);

    // UpdateAI hook, first thing in the landing step: a bot that turned in the air
    // (TravelJumpTurnShare, or a hop while it waits) looks the way it took off again, so its landing, the
    // resumed path and a mounted chain jump all start from the right facing.
    void TravelJumpBeforeLanding(PlayerbotAI* ai);

    // Landing step, before the bot is moved: a shown running jump lands where the client has the bot by now. Sets the jump
    // destination. landAtMs: the jump time that is over.
    void JumpArcLand(PlayerbotAI* ai, uint32 landAtMs);

    // The wait until the bot's next turn, from the AI delay its turn left: shorter
    // while a burst runs, so the bot is back for the landing, the next jump and
    // each step of a turn in the air.
    // Called by BotManager right after the bot's own turn. delayMs when off.
    uint32 TravelJumpTurnWaitMs(PlayerbotAI* ai, uint32 delayMs);

    // Hops while the bot waits (runtime/policy/movement/IdleHopPolicy.h). UpdateAI hook, run every UpdateAI call once
    // LivingWaitJumpShare was above 0: starts a hop, turns the bot in the air, judges the landing. Returns how long the
    // engine must wait at least, 0 for no hop in the air.
    uint32 IdleHopDrive(PlayerbotAI* ai, bool landedNow, uint32 landAtMs);

    // The wait until the bot's next turn, as TravelJumpTurnWaitMs: back for each step of the hop and for the next one.
    uint32 IdleHopTurnWaitMs(PlayerbotAI* ai, uint32 delayMs);

    // A packet of a jump went to at least one real player's client (ShowJumpMove): counted if it is a hop's.
    void IdleHopSeen(Player* bot, JumpShowPolicy::Move kind);

    // Re-reads AiPlayerbot.LivingWaitJump* (startup and `.reload config`).
    void IdleHopReloadConfig();

    // Re-reads AiPlayerbot.TravelJump* (startup and `.reload config`).
    void TravelJumpReloadConfig();

    // The same for AiPlayerbot.JumpSearchSpots (runtime/policy/movement/JumpSearchPolicy.h).
    void JumpSearchReloadConfig();

    // The same for AiPlayerbot.ShowJumpsToPlayers (runtime/policy/movement/JumpShowPolicy.h).
    void JumpShowReloadConfig();

    // --- the run between two jumps (AiPlayerbot.ShowJumpRunStyle, JumpRunPolicy.h) ---

    // While one lives, players do not get the paths and stops this thread launches for the bot. Null: hides nothing.
    class JumpRunHide
    {
    public:
        enum What
        {
            Run,   // the run between two jumps
            Spare, // the straight path that comes with a kept route
            Walk   // the first of a walk's two paths, but no stop (ShowOnePathPerWalk)
        };
        explicit JumpRunHide(Unit const* unit, What what = Run);
        ~JumpRunHide();
        JumpRunHide(JumpRunHide const&) = delete;
        JumpRunHide& operator=(JumpRunHide const&) = delete;
    private:
        Unit const* before;
        What whatBefore;
    };

    // Landing step, right before the landing packet: true when the bot runs on, so the landing keeps "forward" on. The bot
    // then faces the way it goes on.
    bool JumpRunLanding(PlayerbotAI* ai);

    // DoJump, right before it stops the bot: true for a jump out of the run, which needs no stop and no start forward.
    bool JumpRunTakesOff(PlayerbotAI* ai);

    // DoJump, once such a jump is sure and the bot's path is gone. With ShowJumpLeadMs players get the bot's place here (with
    // ShowJumpPlaceAgain also the one at the take-off), and the answer is the time the jump takes off at: its stamp, and the start of its arc. 0: now.
    uint32 JumpRunAnnounce(PlayerbotAI* ai);

    // UpdateAI hook after TravelJumpDrive, once a style above 0 was set: sends the held path, the places of a hidden run,
    // the path when that run ends, and a stop when nothing else ended it.
    void JumpRunDrive(PlayerbotAI* ai);

    // The wait until the bot's next turn, as TravelJumpTurnWaitMs: back for the next of those.
    uint32 JumpRunTurnWaitMs(PlayerbotAI* ai, uint32 delayMs);

    // PlayerbotAI::StopMoving stopped the bot: a held path does not go out any more.
    void JumpRunStopped(PlayerbotAI* ai);

    // The bot moves on a path that players did not get.
    bool JumpRunHidden(Player* bot);

    // Players were sent this move (ShowJumpMove): does it leave the bot running on their screen?
    void JumpRunTold(Player* bot, MovementInfo const& info);

    // Re-reads AiPlayerbot.ShowJumpRunStyle, ShowJumpPathHoldMs, ShowJumpHeartbeatMs, ShowJumpLeadMs and ShowJumpPlaceAgain.
    void JumpRunReloadConfig();

    // The same for AiPlayerbot.ShowOnePathPerWalk (runtime/policy/movement/WalkPathPolicy.h). It works without a jump style.
    void WalkPathReloadConfig();

    // Sends one movement packet of a bot's jump, any jump, to the real players that see the bot, and counts it
    // (PlayerbotAI.cpp). stampMs: when it is due on their clients, 0 = now. False with ShowJumpsToPlayers off: the caller then does what it always did.
    bool ShowJumpMove(Player* bot, uint16 opcode, MovementInfo const& move, JumpShowPolicy::Move kind, uint32 stampMs = 0);
}

// Counters fed from MovementActions.cpp (cheap no-ops while the switch is off).
void TravelJumpNoteRepath(PlayerbotAI* ai);
// An old jump of a bot that stands and is not in combat for the core. fight: its own state is combat (just before the
// first hit or after the last).
void TravelJumpNoteStillJump(bool fight);
