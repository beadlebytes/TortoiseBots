
#include "playerbot/playerbot.h"
#include "playerbot/TurnProfile.h"
#include "playerbot/SlowTurnNote.h"
#include "ThreadWaits.h"
#include "playerbot/policy/travel/TurnDeadlinePolicy.h"
#include <stdarg.h>
#include <chrono>
#include <cstring>
#include <iomanip>
#include <utility>
#ifdef _WIN32
#include <intrin.h>
#else
#include <ctime>
#endif

#include "Engine.h"
#include "playerbot/PlayerbotAIConfig.h"
// #include "playerbot/PerformanceMonitor.h" // E2E green
#include "playerbot/BotActionLog.h"
#include "playerbot/ForceRebuffPolicy.h"
#include "playerbot/RunTuningConfig.h"
#include "host/ModuleLog.h"
#include "playerbot/strategy/SerialOnlyActions.h"
#include "runtime/T4ParallelAudit.h"
#include "runtime/LockWaitStats.h"
#include "../../../runtime/AsyncMovePlanPolicy.h"
#include "../../../runtime/ObservabilityEmitter.h"
#include "../../../runtime/WhyTrace.h"

#ifdef BUILD_ELUNA
#include "LuaEngine/LuaEngine.h"
#endif

using namespace ai;
// M1 decision trail: short engine-state label so TICK lines identify which of
// the four engines (combat/non-combat/dead/reaction) emitted a decision.
static const char* BotStateName(BotState state)
{
    switch (state)
    {
        case BotState::BOT_STATE_COMBAT: return "combat";
        case BotState::BOT_STATE_NON_COMBAT: return "non-combat";
        case BotState::BOT_STATE_DEAD: return "dead";
        case BotState::BOT_STATE_REACTION: return "reaction";
        default: return "all";
    }
}

Engine::Engine(PlayerbotAI* ai, AiObjectContext *factory, BotState state) : PlayerbotAIAware(ai), aiObjectContext(factory), state(state)
{
    lastRelevance = 0.0f;
    lastExecutedAction = nullptr;
}

bool ActionExecutionListeners::Before(Action* action, const Event& event)
{
    bool result = true;
    for (std::list<ActionExecutionListener*>::iterator i = listeners.begin(); i!=listeners.end(); i++)
    {
        result &= (*i)->Before(action, event);
    }
    return result;
}

void ActionExecutionListeners::After(Action* action, bool executed, const Event& event)
{
    for (std::list<ActionExecutionListener*>::iterator i = listeners.begin(); i!=listeners.end(); i++)
    {
        (*i)->After(action, executed, event);
    }
}

void ActionExecutionListeners::Outcome(Action* action, ActionOutcome outcome, const Event& event, float baseRelevance, float relevance)
{
    for (std::list<ActionExecutionListener*>::iterator i = listeners.begin(); i!=listeners.end(); i++)
    {
        (*i)->Outcome(action, outcome, event, baseRelevance, relevance);
    }
}

bool ActionExecutionListeners::OverrideResult(Action* action, bool executed, const Event& event)
{
    bool result = executed;
    for (std::list<ActionExecutionListener*>::iterator i = listeners.begin(); i!=listeners.end(); i++)
    {
        result = (*i)->OverrideResult(action, result, event);
    }
    return result;
}

bool ActionExecutionListeners::AllowExecution(Action* action, const Event& event)
{
    bool result = true;
    for (std::list<ActionExecutionListener*>::iterator i = listeners.begin(); i!=listeners.end(); i++)
    {
        result &= (*i)->AllowExecution(action, event);
    }
    return result;
}

ActionExecutionListeners::~ActionExecutionListeners()
{
    for (std::list<ActionExecutionListener*>::iterator i = listeners.begin(); i!=listeners.end(); i++)
    {
        delete *i;
    }
    listeners.clear();
}


Engine::~Engine(void)
{
    Reset();

    strategies.clear();
}

bool Engine::Reset()
{
    if (inDoNextAction)
    {
        reinitPending = true;
        LogAction("S:reinit deferred");
        return false;
    }

    ActionNode* action = NULL;
    do
    {
        action = queue.Pop();
        if (!action) break;
        delete action;
    } while (true);

    for (std::list<TriggerNode*>::iterator i = triggers.begin(); i != triggers.end(); i++)
    {
        TriggerNode* trigger = *i;
        delete trigger;
    }
    triggers.clear();

    for (std::list<Multiplier*>::iterator i = multipliers.begin(); i != multipliers.end(); i++)
    {
        Multiplier* multiplier = *i;
        delete multiplier;
    }
    multipliers.clear();

    return true;
}
std::string Engine::FailureKey(Action* action, Event& event, ActionResult result) const
{
    uint64_t targetGuid = 0;
    if (Unit* target = action->GetTarget())
        targetGuid = target->GetObjectGuid().GetRawValue();
    // RPG actions expose self as target; distinguish their destination too.
    uint64_t destGuid = aiObjectContext->GetValue<GuidPosition>("rpg target")->Get().GetRawValue();
    return ActionFailureBackoff::Key(action->getName(), event.getSource(), targetGuid, destGuid,
        static_cast<uint32_t>(result));
}

bool Engine::AllowBackgroundRetry(Action* action, Event& event) const
{
    Player* const bot = ai->GetBot();
    return sPlayerbotAIConfig.failedActionRetryBaseMs && sPlayerbotAIConfig.failedActionRetryMaxMs &&
        state == BotState::BOT_STATE_NON_COMBAT && bot && bot->IsAlive() && !bot->IsInCombat() &&
        !ai->HasRealPlayerMaster() && !ai->IsRealPlayer() && !ai->IsOwnedBot() &&
        !action->IsReaction() && !event.getOwner() && event.getPacket().empty() &&
        action->getRelevance() < ACTION_HIGH;
}

bool Engine::IsFailureBackedOff(Action* action, Event& event) const
{
    if (!AllowBackgroundRetry(action, event))
        return false;
    return actionFailures.IsBackedOff(FailureKey(action, event, ACTION_RESULT_FAILED),
        WorldTimer::getMSTime()) ||
        actionFailures.IsBackedOff(FailureKey(action, event, ACTION_RESULT_IMPOSSIBLE),
        WorldTimer::getMSTime());
}

void Engine::RecordFailure(Action* action, Event& event, ActionResult result)
{
    if (!AllowBackgroundRetry(action, event))
        return;
    actionFailures.Record(FailureKey(action, event, result), WorldTimer::getMSTime(),
        sPlayerbotAIConfig.failedActionRetryBaseMs, sPlayerbotAIConfig.failedActionRetryMaxMs,
        sPlayerbotAIConfig.failedActionCacheMaxEntries, sPlayerbotAIConfig.failedActionCacheTtlMs);

    if (sObservabilityEmitter.IsEnabled() && ai && ai->GetBot() && action)
    {
        Unit* target = action->GetTarget();
        std::string targetName = target ? target->GetName() : "";
        sObservabilityEmitter.OnActionFailed(ai->GetBot(), action->getName(), targetName);
    }
}

void Engine::NoteOutcome(Action* action, char result, bool zeroed)
{
    if (!action)
        return;
    std::string const& name = action->getName();
    // H-mover diag (UnstuckTrip row): the watched movers' outcomes.
    int const watched = TortoiseBots::WatchedAction(name);
    if (watched >= 0)
        ai->NoteMoverOutcome(static_cast<std::uint32_t>(watched), TortoiseBots::OutcomeOfLetter(result, zeroed));
    std::strncpy(lastOutcomeName, name.c_str(), sizeof(lastOutcomeName) - 1);
    lastOutcomeName[sizeof(lastOutcomeName) - 1] = '\0';
    lastOutcomeResult = result;
    // Only a verdict that says the action did not run carries a cast-check reason.
    lastOutcomeCastFail = (result == 'F' || result == 'I') ? static_cast<uint32>(ai->GetLastCastCheckFail()) : 0;
}

void Engine::ClearActionFailures(Action* action, Event& event)
{
    actionFailures.Clear(FailureKey(action, event, ACTION_RESULT_FAILED),
        FailureKey(action, event, ACTION_RESULT_IMPOSSIBLE));
}

void Engine::RefreshFailureContext()
{
    Player* const bot = ai->GetBot();
    if (!bot)
        return;
    // Any physical or resource change can unstick a failure: moved, looted,
    // healed, regained mana. Map changes clear through the transition path.
    if (failX != bot->GetPositionX() || failY != bot->GetPositionY() || failZ != bot->GetPositionZ() ||
        failMoney != bot->GetMoney() || failHealth != bot->GetHealth() ||
        failMana != bot->GetPower(POWER_MANA))
        actionFailures.ClearAll();
    failX = bot->GetPositionX(); failY = bot->GetPositionY(); failZ = bot->GetPositionZ();
    failMoney = bot->GetMoney(); failHealth = bot->GetHealth(); failMana = bot->GetPower(POWER_MANA);
    actionFailures.Prune(WorldTimer::getMSTime(), sPlayerbotAIConfig.failedActionCacheTtlMs);
}

void Engine::DrainQueue()
{
    ActionNode* node = NULL;
    do
    {
        node = queue.Pop();
        if (!node) break;
        delete node;
    } while (true);
}

void Engine::Init()
{
    if (!Reset())
        return;

    for (std::map<std::string, Strategy*>::iterator i = strategies.begin(); i != strategies.end(); i++)
    {
        Strategy* strategy = i->second;
        strategy->InitMultipliers(multipliers, state);
        strategy->InitTriggers(triggers, state);
        std::vector<Multiplier*> modernMultipliers;
        strategy->InitMultipliers(modernMultipliers);
        for (Multiplier* multiplier : modernMultipliers)
            multipliers.push_back(multiplier);

        std::vector<TriggerNode*> modernTriggers;
        strategy->InitTriggers(modernTriggers);
        for (TriggerNode* trigger : modernTriggers)
            triggers.push_back(trigger);

        MultiplyAndPush(strategy->getDefaultActions(state), 0.0f, false, Event(), "default");
        MultiplyAndPush(strategy->getDefaultActions(), 0.0f, false, Event(), "default");
    }

    // M2 anchor: one line per graph rebuild so topology changes (and only
    // topology changes) are visible in the trail. Proves the no-op
    // property: a ChangeStrategy that leaves the signature unchanged runs
    // no rebuild and emits no anchor.
    LogAction("S:init done state=%s strats=%s triggers=%u multipliers=%u",
        BotStateName(state), StrategySignature().c_str(),
        (unsigned)triggers.size(), (unsigned)multipliers.size());

}

namespace
{
// How long this thread really ran, as opposed to waited (a lock, the disk, another program on the processor). On Windows
// both counts are in the processor's own clock steps, so only their ratio is used; GetThreadTimes moves in steps of 15 ms.
struct ThreadRun
{
    bool known = false;
    std::uint64_t ran = 0; // clock steps on Windows, else us
    std::uint64_t all = 0; // Windows only
    static ThreadRun Now()
    {
        ThreadRun run;
#ifdef _WIN32
        ULONG64 steps = 0;
        run.known = QueryThreadCycleTime(GetCurrentThread(), &steps) != 0;
        run.ran = steps;
        run.all = __rdtsc();
#else
        timespec t{};
        run.known = clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t) == 0;
        run.ran = std::uint64_t(t.tv_sec) * 1000000 + std::uint64_t(t.tv_nsec) / 1000;
#endif
        return run;
    }
    // Since start, which took wallUs; -1: not known.
    std::int64_t RanUs(ThreadRun const& start, std::uint64_t wallUs) const
    {
        if (!known || !start.known || ran < start.ran)
            return -1;
#ifdef _WIN32
        if (all <= start.all)
            return -1;
        return static_cast<std::int64_t>(double(wallUs) * double(ran - start.ran) / double(all - start.all));
#else
        return static_cast<std::int64_t>(ran - start.ran);
#endif
    }
};

// The waits at the module's own counted locks so far: the stored values' and the bots' list (LockWait), the phase lock.
std::uint64_t ModuleLockWaitUs()
{
    return TortoiseBots::LockWait::ThreadWaitUs() + TortoiseBots::T4::ThreadPhaseLockWaitUs();
}

// The "slow turn" line (playerbot/SlowTurnNote.h) of a top-level DoNextAction.
struct SlowTurnGuard
{
    // Set at the start of the outermost turn only; the others write no line.
    ThreadRun startRun;
    ThreadWaits::Counts startWaits;
    std::uint64_t startLockUs = 0;
    PlayerbotAI* ai;
    bool on;
    std::uint64_t startUs;
    SlowTurnGuard(PlayerbotAI* a, bool top) : ai(a), on(top), startUs(top ? slowturn::NowUs() : 0)
    {
        if (!on)
            return;
        slowturn::TurnNote& note = slowturn::Current();
        if (note.depth == 0)
        {
            note = slowturn::TurnNote();
            startWaits = ThreadWaits::Mine();
            startLockUs = ModuleLockWaitUs();
            startRun = ThreadRun::Now();
        }
        ++note.depth;
    }
    ~SlowTurnGuard()
    {
        if (!on)
            return;
        // Only the outermost turn reports (a reaction engine's turn inside an action is part of it).
        if (--slowturn::Current().depth != 0)
            return;
        std::uint64_t const nowUs = slowturn::NowUs();
        std::uint64_t const us = nowUs - startUs;
        if (us < slowturn::kSlowTurnUs)
            return;
        // Under kSlowTurnAlwaysUs one line a second at most; at or over it, every turn (move plan step 1).
        static std::atomic<std::uint64_t> lastLineUs{0};
        bool const lineDue = us < slowturn::kSlowTurnAlwaysUs && slowturn::LineDue(lastLineUs, nowUs);
        if (!slowturn::TurnLineWanted(us, lineDue))
            return;
        slowturn::TurnWaits waits;
        waits.turnUs = us;
        waits.ranUs = ThreadRun::Now().RanUs(startRun, us);
        ThreadWaits::Counts const& counts = ThreadWaits::Mine();
        waits.logs = counts.log.count - startWaits.log.count;
        waits.logUs = counts.log.us - startWaits.log.us;
        waits.moduleLockUs = ModuleLockWaitUs() - startLockUs;
        waits.tileLocks = counts.tileLock.count - startWaits.tileLock.count;
        waits.tileLockUs = counts.tileLock.us - startWaits.tileLock.us;
        waits.mapLoads = counts.mapLoad.count - startWaits.mapLoad.count;
        waits.mapLoadUs = counts.mapLoad.us - startWaits.mapLoad.us;
        slowturn::TurnNote const& note = slowturn::Current();
        Player* const bot = ai ? ai->GetBot() : nullptr;
        std::string const action = note.slowAction.empty() ? std::string("none") : note.slowAction;
        char flee[320] = "";
        if (note.flees)
            snprintf(flee, sizeof(flee), ", flee %u (%u ms, %s): setup %u ms, headings %u (%u skipped), sight %u (%u ms), "
                "path checks %u (%u ms), moves %u (%u ms), member runs %u (%u ms), trail %u ms",
                note.flees, uint32(note.fleeUs / 1000), note.fleeResult, uint32(note.fleeSetupUs / 1000), note.fleeHeadings,
                note.fleeSkipped, note.fleeSights, uint32(note.fleeSightUs / 1000), note.fleePaths, uint32(note.fleePathUs / 1000),
                note.fleeMoves, uint32(note.fleeMoveUs / 1000), note.fleeMemberRuns, uint32(note.fleeMemberUs / 1000),
                uint32(note.fleeTrailUs / 1000));
        sLog.outString("TortoiseBots: slow turn: %s map %u instance %u band=%s: %u ms, slowest action %s %u ms, "
            "end walks %u (%u ms, longest %u ms), grace=%u, route plans %u (%u ms): direct %u (%u ms), "
            "start walks %u (%u ms), node searches %u (%u ms)%s%s%s%s",
            bot ? bot->GetName() : "-", bot ? bot->GetMapId() : 0u, bot ? bot->GetInstanceId() : 0u,
            ai ? ai->CadenceBandName() : "na", uint32(us / 1000), action.c_str(), uint32(note.slowActionUs / 1000), note.endWalks,
            uint32(note.endWalkUs / 1000), uint32(note.endWalkMaxUs / 1000),
            ai::turndeadline::GraceNow() ? 1u : 0u, note.routePlans, uint32(note.routeUs / 1000),
            note.directTries, uint32(note.directUs / 1000), note.startWalks, uint32(note.startWalkUs / 1000),
            note.nodeSearches, uint32(note.nodeSearchUs / 1000), flee, slowturn::JumpPart(note).c_str(),
            slowturn::WanderPart(note).c_str(), slowturn::WaitPart(note, waits).c_str());
    }
};
}

namespace
{
// W-b (SerialOnlyActions.h): AiPlayerbot.SerialOnlyActions (default 0), read once at the first use.
bool SerialOnlyActionsOn()
{
    static bool const on = []()
    {
        bool const v = TortoiseBots::RunTuningConfFlag("SerialOnlyActions") != 0;
        sLog.outString("TortoiseBots: run switch AiPlayerbot.SerialOnlyActions: %s (W-b: a serial-only action reached in "
            "a parallel phase waits for a serial turn)", v ? "1" : "0");
        return v;
    }();
    return on;
}

// T5-W W2: in a world turn of a parallel phase (only ParallelWorldTurns 2 runs one: the turn's tier is set) the table
// always applies, whatever AiPlayerbot.SerialOnlyActions says; a dungeon turn of T4's phase follows the switch, as before.
bool SerialOnlyInThisTurn()
{
    return SerialOnlyActionsOn() || TortoiseBots::T4::PhaseBot().tier != 0;
}

// W-b: the table's name when the action is serial-only and the turn is in a parallel phase; the bot's next turn is
// then asked to be serial and the deferral counted. nullptr: run it here.
// The table's name for the action: the W-b table, and in a world turn (its tier set) the death actions too.
char const* SerialOnlyName(Action* action)
{
    if (char const* const name = ai::SerialOnly::Find(action->getName()))
        return name;
    return TortoiseBots::T4::PhaseBot().tier != 0 ? ai::SerialOnly::FindWorldTurn(action->getName()) : nullptr;
}

char const* SerialOnlyDeferral(PlayerbotAI* ai, Action* action)
{
    // T5-W W1: an observe-only world turn (AiPlayerbot.ParallelWorldTurns 1) counts each serial-only action it reaches,
    // with the switch on or off, and runs it as before.
    if (TortoiseBots::T4::ObservingPhase())
    {
        if (char const* const name = SerialOnlyName(action))
            TortoiseBots::T4::NoteWouldAsk(name);
        return nullptr;
    }
    if (!TortoiseBots::T4::InParallelBotPhase() || !ai || !ai->GetBot())
        return nullptr;
    // W2c: deferred in any parallel phase, as its Execute already was, but kept queued (SerialOnlyActions.h).
    if (char const* const name = ai::SerialOnly::FindAnyPhase(action->getName()))
    {
        TortoiseBots::T4::RequestSerialTurn(ai->GetBot()->GetGUIDLow(), name);
        ai::SerialOnly::NoteDeferred(name);
        return name;
    }
    if (!SerialOnlyInThisTurn())
        return nullptr;
    char const* const name = SerialOnlyName(action);
    if (!name || !ai::SerialOnly::DeferInPhase(ai->GetBot()->GetGUIDLow(), name))
        return nullptr;
    return name;
}
}

bool ai::SerialOnly::DeferInPhase(std::uint32_t guidLow, char const* why)
{
    if (guidLow && TortoiseBots::T4::ObservingPhase())
        TortoiseBots::T4::NoteWouldAsk(why); // T5-W W1: counted; done here as before
    if (!guidLow || !TortoiseBots::T4::InParallelBotPhase() || !SerialOnlyInThisTurn())
        return false;
    TortoiseBots::T4::RequestSerialTurn(guidLow, why);
    NoteDeferred(why);
    return true;
}

// AiPlayerbot.ActionPickCompare 2 (test only): times one decision in all four ways. It copies the queue before the
// triggers and notes what they fire; Run then queues the same again on copies of that queue, with the code the turn
// itself uses. A trigger is not checked a second time, that could change something or roll a random number; only the chat
// and packet triggers are, which do nothing without their event. The turn's own queue stays as it is.
struct Engine::PickTimer
{
    explicit PickTimer(Engine& e) : engine(e)
    {
        if (actionpick::Compare().load(std::memory_order_relaxed) != 2)
            return;
        start = std::make_unique<Queue>();
        e.queue.CopyTo(*start);
        e.pickTimer = this;
    }

    ~PickTimer()
    {
        engine.pickTimer = nullptr;
        engine.pickTimedCache = -1;
        if (start)
            start->Clear();
    }

    PickTimer(PickTimer const&) = delete;
    PickTimer& operator=(PickTimer const&) = delete;

    void Fired(TriggerNode* node, Event const& event) { fired.emplace_back(node, event); }

    void Run(bool minimal)
    {
        if (!start)
            return;
        static uint16_t profSlot = 0;
        turnprof::SectionScope profSection(profSlot, "engine pick compare");
        turnprof::Pause const pause; // the real turn pays for no profile, and its lines must not hold these pushes
        engine.pickTimer = nullptr;
        actionpick::Counts const counts = engine.pickCounts;
        uint64_t const number = actionpick::TheStats().started.fetch_add(1, std::memory_order_relaxed);
        uint64_t ns[actionpick::WAYS] = {};
        for (int place = 0; place < actionpick::WAYS; ++place)
        {
            int const way = actionpick::WayAt(number, place);
            ns[way] = Time((way & 1) != 0, (way & 2) != 0, minimal);
        }
        engine.pickCounts = counts;
        actionpick::NoteTimed(ns);
    }

private:
    uint64_t Time(bool cache, bool skip, bool minimal)
    {
        Queue trial;
        start->CopyTo(trial);
        engine.queue.Swap(trial);
        engine.pickTimedCache = cache ? 1 : 0;
        auto const begin = std::chrono::steady_clock::now();
        // Every way walks the whole list, like the real pass; only the chat and packet triggers differ.
        int rebuffBypass = -1;
        for (TriggerNode* const node : engine.triggers)
        {
            if (!node || !node->FiresOnlyOnEvent())
                continue;
            Trigger* const trigger = node->getTrigger();
            if (skip && !trigger->IsAlreadyTriggered())
            {
                ++engine.pickCounts.skipped;
                continue;
            }
            if (!trigger->IsAlreadyTriggered() && !trigger->needCheck(rebuffBypass))
                continue;
            if (minimal && node->getFirstRelevance() < 100)
                continue;
            Event const event = trigger->Check();
            if (!!event)
                ++engine.pickCounts.skipped; // never: the walk has reset them all
        }
        for (auto const& [node, event] : fired)
        {
            if (skip)
                engine.PushHandlers(node, event);
            else
                engine.MultiplyAndPush(node->getHandlers(), 0.0f, false, event, "trigger");
        }
        engine.PushDefaultActions();
        auto const end = std::chrono::steady_clock::now();
        engine.pickTimedCache = -1;
        engine.queue.Swap(trial);
        trial.Clear();
        return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(end - begin).count());
    }

    Engine& engine;
    std::unique_ptr<Queue> start;
    std::vector<std::pair<TriggerNode*, Event>> fired;
};

bool Engine::DoNextAction(Unit* unit, int depth, bool minimal, bool isStunned)
{
    SlowTurnGuard const slowTurn(ai, depth == 0);
    // Turn profile sections (AiPlayerbot.TurnProfile): they split the part of a turn that is
    // not inside a trigger, value or action. Each costs one branch when the profile is off.
    static uint16_t profSlot = 0;
    turnprof::SectionScope profSection(profSlot, "engine do next action");
    // Hot path: this tick line used to format + append + trim + detail-log on
    // every DoNextAction call. LogAction early-outs for groupless bots, but
    // only after that work; skip the call itself when it would be a no-op.
    // lastAction keeps every other PUSH/A/T line, so .bot action output is unchanged.
    if (!sPlayerbotAIConfig.logInGroupOnly || (ai->GetBot() && ai->GetBot()->GetGroup()))
        LogAction("--- AI Tick --- state=%s strats=%s", BotStateName(state), StrategySignature().c_str());
    if (sPlayerbotAIConfig.logValuesPerTick)
        LogValues();

    bool actionExecuted = false;
    ActionBasket* basket = NULL;

    // Issue #84 (P2): never run queued work while phased out of the world.
    // The ack path bumps the AI's transition generation (ticks are skipped
    // while teleporting), so arrival drains even for short same-map hops the
    // position detector cannot see. Map id + 3D continuity backstop transfers
    // the ack path never sees. Drain is local: no Reset()/Init() interplay,
    // strategies and triggers are untouched. Walking across zone lines
    // moves continuously and never drains.
    Player* const tickBot = ai->GetBot();
    if (!tickBot)
        return false;
    uint32_t const tickMapId = tickBot->GetMapId();
    TransitionTracker::Event const transition = transitions.Update(tickBot->IsInWorld(),
        tickBot->IsBeingTeleported(), tickMapId,
        tickBot->GetPositionX(), tickBot->GetPositionY(), tickBot->GetPositionZ(),
        ai->GetTransitionGeneration());
    if (transition == TransitionTracker::AWAY)
        return false;
    if (transition != TransitionTracker::NONE)
    {
        LogAction("transition %d on map %u: draining %s queue", (int)transition, tickMapId, BotStateName(state));
        DrainQueue();
        actionFailures.ClearAll();
    }
    RefreshFailureContext();

    bool const wasInDoNextAction = inDoNextAction;
    inDoNextAction = true;

    time_t currentTime = time(0);
    {
        static uint16_t profSlot = 0;
        turnprof::SectionScope profSection(profSlot, "engine context update");
        aiObjectContext->Update();
    }
    // Force-rebuff cycle roll (donor RollBuffPendingCycle): the per-tick
    // "buff proposed / buff pending" flags clear at tick start so each tick
    // re-derives them from its own trigger evaluations and casts.
    aiObjectContext->GetValue<bool>("manual bool", "force rebuff buff proposed")->Set(false);
    aiObjectContext->GetValue<bool>("manual bool", "force rebuff buff pending")->Set(false);
    {
        PickTimer timer(*this);
        ProcessTriggers(minimal);
        PushDefaultActions();
        timer.Run(minimal);
    }
    actionpick::NoteQueue(static_cast<uint64_t>(queue.Size()));

    // `.bot why`: the tick's candidate set, taken before the loop so the work
    // the loop pushes itself (continuers, prerequisite requeues) is not
    // reported as an action that lost.
    if (TortoiseBots::WhyTraceService::Instance().Traces(ai))
    {
        std::vector<PendingAction> pending;
        queue.Snapshot(pending, 64);
        std::vector<std::pair<std::string, float>> snapshot;
        snapshot.reserve(pending.size());
        for (PendingAction const& entry : pending)
            snapshot.emplace_back(entry.name, entry.relevance);
        TortoiseBots::WhyTraceService::Instance().NoteTickStart(
            ai->GetBot()->GetObjectGuid().GetRawValue(), snapshot);
    }

    std::vector<Action*> modifiedActions;
    // Actions a multiplier VETOED (factor 0) in this tick. modifiedActions above exempts an
    // action from the multipliers once it has been re-queued with its lowered relevance -
    // fine for a lowered relevance, which travels with the re-queued basket, but the same
    // Action object also arrives in OTHER baskets of the same tick (as the prerequisite of
    // three different abilities, say), and those carried their original relevance straight
    // past every multiplier: a vetoed "reach melee" still ran as the prerequisite of
    // "melee", "shield bash" and "thunder clap". A veto holds for the whole tick.
    std::vector<Action*> vetoedActions;

    int iterations = 0;
    int iterationsPerTick = queue.Size() * (minimal ? (uint32)(sPlayerbotAIConfig.iterationsPerTick / 2) : sPlayerbotAIConfig.iterationsPerTick);
    do
    {
        // Issue #84: an action can teleport the bot (hearth, taxi, summon).
        // Stop the walk at that ownership boundary and mark the tracker away
        // so arrival drains even if the generation bump was somehow missed.
        // No reinit: queue stays for arrival.
        if (!tickBot->IsInWorld() || tickBot->IsBeingTeleported() || tickBot->GetMapId() != tickMapId)
        {
            transitions.NoteAway();
            LogAction("transition mid-walk: stopping %s queue", BotStateName(state));
            break;
        }
        basket = queue.Peek();
        if (basket)
        {
            float relevance = basket->getRelevance(), oldRelevance = relevance; // just for reference
            bool skipPrerequisites = basket->isSkipPrerequisites();
            Event event = basket->getEvent();
            if (minimal && (relevance < 100))
            {
                // Queue::Peek returns the highest relevance basket, so every
                // remaining basket is also below the minimal cutoff. Defer the
                // queue intact rather than repeatedly peeking the same entry
                // until the iteration budget is exhausted.
                LogAction("minimal tick defers low-relevance queue");
                break;
            }
            // NOTE: queue.Pop() deletes basket
            ActionNode* actionNode = queue.Pop();
            Action* action = InitializeAction(actionNode);

            std::string actionName = (action ? action->getName() : "unknown");
            if (!event.getSource().empty())
                actionName += " <" + event.getSource() + ">";

            // E2E green: PerformanceMonitor stub

            if(action)
                action->setRelevance(relevance);

            if (!action)
            {
                if (sPlayerbotAIConfig.CanLogAction(ai, actionNode->getName(), false, ""))
                {
                    std::ostringstream out;
                    out << "try: ";
                    out << actionNode->getName();
                    out << " unknown (";

                    out << std::fixed << std::setprecision(3);
                    out << relevance << ")";

                    if (!event.getSource().empty())
                        out << " [" << event.getSource() << "]";

                    if (ai->GetMaster())
                    {
                        ai->TellPlayerNoFacing(ai->GetMaster(), out, PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, true, false);
                    }
                    else
                    {
                        ai->GetBot()->Say(out.str(), (ai->GetBot()->GetTeam() == ALLIANCE ? LANG_COMMON : LANG_ORCISH));
                    }
                }
                LogAction("A:%s - UNKNOWN src=%s base=%.3f", actionNode->getName().c_str(), event.getSource().c_str(), relevance);
            }
            else
            {
                bool isUseful = false;
                ai->ClearLastCastCheckFail();
                if (!isStunned || action->isUsefulWhenStunned())
                {
                    // E2E green: PerformanceMonitor stub
                    static uint16_t profSlot = 0;
                    turnprof::SectionScope profSection(profSlot, "engine useful check");
                    isUseful = action->isUseful();
// E2E green: pmo stub
                }

                if (isUseful)
                {
                    if (std::find(vetoedActions.begin(), vetoedActions.end(), action) != vetoedActions.end())
                    {
                        relevance = 0.0f;
                        action->setRelevance(relevance);
                        LogAction("A:%s - vetoed earlier this tick", action->getName().c_str());
                        NoteOutcome(action, 'V');
                    }
                    else if (std::find(modifiedActions.begin(), modifiedActions.end(), action) == modifiedActions.end())
                    {
                        static uint16_t profSlot = 0;
                        turnprof::SectionScope profSection(profSlot, "engine multipliers");
                        for (std::list<Multiplier*>::iterator i = multipliers.begin(); i != multipliers.end(); i++)
                        {
                            Multiplier* multiplier = *i;
                            // M1 decision trail: record each multiplier that changes a
                            // candidate's relevance (factor != 1), not just the one
                            // that zeroes it. Silent factors are the usual reason a
                            // sensible rotation looks arbitrary in hindsight.
                            float beforeMult = relevance;
                            float factor = multiplier->GetValue(action);
                            relevance *= factor;

                            action->setRelevance(relevance);
                            if (factor != 1.0f)
                                LogAction("A:%s - MULT %s x%.3f (%.3f->%.3f)", action->getName().c_str(), multiplier->getName().c_str(), factor, beforeMult, relevance);
                            if (!relevance)
                            {
                                LogAction("Multiplier %s made action %s useless", multiplier->getName().c_str(), action->getName().c_str());
                                vetoedActions.push_back(action);
                                break;
                            }
                        }
                    }
                    // Issue #84 (P1): the backoff gate runs before
                    // prerequisites and the possibility check. A backing-off
                    // background action is dropped here (not executed, no
                    // alternatives, no prereq work). Its trigger re-fires
                    // while the cause persists, so execution resumes on
                    // expiry without queue churn.
                    if (IsFailureBackedOff(action, event))
                    {
                        LogAction("A:%s - BACKOFF src=%s base=%.3f eff=%.3f", action->getName().c_str(), event.getSource().c_str(), oldRelevance, relevance);
                        NoteOutcome(action, 'V');
                        actionExecutionListeners.Outcome(action, ActionOutcome::Backoff, event, oldRelevance, relevance);
                        delete actionNode;
                        continue;
                    }

                    ActionBasket* peekAction = queue.Peek();
                    if (relevance < oldRelevance && peekAction && peekAction->getRelevance() > relevance) //Relevance changed. Try again.
                    {
                        modifiedActions.push_back(action);
                        PushAgain(actionNode, relevance, event);
                        continue;
                    }

                    if (!skipPrerequisites)
                    {
                        LogAction("A:%s - PREREQ src=%s base=%.3f eff=%.3f", action->getName().c_str(), event.getSource().c_str(), oldRelevance, relevance);
                        if (MultiplyAndPush(actionNode->getPrerequisites(), relevance + 0.02, false, event, "prereq"))
                        {
                            NoteOutcome(action, 'P');
                            actionExecutionListeners.Outcome(action, ActionOutcome::Prereq, event, oldRelevance, relevance);
                            PushAgain(actionNode, relevance + 0.01, event);
                            continue;
                        }
                    }

                    // E2E green: PerformanceMonitor stub
                    bool isPossible = false;
                    {
                        static uint16_t profSlot = 0;
                        turnprof::SectionScope profSection(profSlot, "engine possible check");
                        isPossible = action->isPossible();
                    }
// E2E green: pmo stub

                    if (isPossible && relevance && SerialOnlyDeferral(ai, action))
                    {
                        // W-b: not a failure (no backoff, no alternatives). The action stays queued with its event,
                        // the walk ends, and the serial turn the deferral asked for runs it.
                        LogAction("A:%s - DEFERRED to a serial turn (serial-only) src=%s", action->getName().c_str(),
                            event.getSource().c_str());
                        PushAgain(actionNode, relevance, event);
                        break;
                    }
                    if (isPossible && relevance)
                    {
                        // E2E green: PerformanceMonitor stub
                        action->BeforeExecute();
                        actionExecuted = ListenAndExecute(action, event);
// E2E green: pmo stub

#ifdef PLAYERBOT_ELUNA
                        // used by eluna
                        if (Eluna* e = ai->GetBot()->GetEluna())
                            e->OnActionExecute(ai, action->getName(), actionExecuted);
#endif

                        if (actionExecuted)
                        {
                            LogAction("A:%s - OK src=%s base=%.3f eff=%.3f", action->getName().c_str(), event.getSource().c_str(), oldRelevance, relevance);
                            NoteOutcome(action, 'O');
                            actionExecutionListeners.Outcome(action, ActionOutcome::Ok, event, oldRelevance, relevance);
                            botdiag::CountAction(ai->GetBot() ? ai->GetBot()->GetClass() : 0, action->getName().c_str(), true);
                            ClearActionFailures(action, event);
                            MultiplyAndPush(actionNode->getContinuers(), 0, false, event, "cont");
                            lastRelevance = relevance;
                            delete actionNode;
                            break;
                        }
                        else
                        {
                            LogAction("A:%s - FAILED src=%s base=%.3f eff=%.3f%s", action->getName().c_str(), event.getSource().c_str(), oldRelevance, relevance,
                                action->GetFailNote().c_str());
                            NoteOutcome(action, 'F');
                            actionExecutionListeners.Outcome(action, ActionOutcome::Failed, event, oldRelevance, relevance);
                            botdiag::CountAction(ai->GetBot() ? ai->GetBot()->GetClass() : 0, action->getName().c_str(), false);
                            RecordFailure(action, event, ACTION_RESULT_FAILED);
                            MultiplyAndPush(actionNode->getAlternatives(), relevance + 0.03, false, event, "alt");
                        }
                    }
                    else
                    {
                        if (sPlayerbotAIConfig.CanLogAction(ai,actionNode->getName(), false, ""))
                        {
                            std::ostringstream out;
                            out << "try: ";
                            out << action->getName();
                            out << " impossible (";

                            out << std::fixed << std::setprecision(3);
                            out << action->getRelevance() << ")";

                            if (!event.getSource().empty())
                                out << " [" << event.getSource() << "]";

        if (ai->GetMaster())
                            {
                                ai->TellPlayerNoFacing(ai->GetMaster(), out, PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, true, false);
                            }
                            else
                            {
                                ai->GetBot()->Say(out.str(), (ai->GetBot()->GetTeam() == ALLIANCE ? LANG_COMMON : LANG_ORCISH));
                            }
                        }
                        LogAction("A:%s - IMPOSSIBLE src=%s base=%.3f eff=%.3f", action->getName().c_str(), event.getSource().c_str(), oldRelevance, relevance);
                        NoteOutcome(action, 'I', isPossible);
                        // A possible action that got here had its relevance zeroed by a multiplier.
                        actionExecutionListeners.Outcome(action, isPossible ? ActionOutcome::Vetoed : ActionOutcome::Impossible, event, oldRelevance, relevance);
                        botdiag::CountAction(ai->GetBot() ? ai->GetBot()->GetClass() : 0, action->getName().c_str(), false);
                        RecordFailure(action, event, ACTION_RESULT_IMPOSSIBLE);
                        MultiplyAndPush(actionNode->getAlternatives(), relevance + 0.03, false, event, "alt");
                    }
                }
                else
                {
                    if (sPlayerbotAIConfig.CanLogAction(ai,actionNode->getName(), false, ""))
                    {
                        std::ostringstream out;
                        out << "try: ";
                        out << action->getName();
                        out << " useless (";

                        out << std::fixed << std::setprecision(3);
                        out << action->getRelevance() << ")";

                        if (!event.getSource().empty())
                            out << " [" << event.getSource() << "]";

        if (ai->GetMaster())
                        {
                            ai->TellPlayerNoFacing(ai->GetMaster(), out, PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, true, false);
                        }
                        else
                        {
                            ai->GetBot()->Say(out.str(), (ai->GetBot()->GetTeam() == ALLIANCE ? LANG_COMMON : LANG_ORCISH));
                        }
                    }
                    lastRelevance = relevance;
                    LogAction("A:%s - USELESS src=%s base=%.3f eff=%.3f", action->getName().c_str(), event.getSource().c_str(), oldRelevance, relevance);
                    NoteOutcome(action, 'U');
                    actionExecutionListeners.Outcome(action, ActionOutcome::Useless, event, oldRelevance, relevance);
                }
            }
            delete actionNode;
        }
    }
    while (basket && ++iterations <= iterationsPerTick);

    /*
    if (!basket)
    {
        lastRelevance = 0.0f;
        PushDefaultActions();
        if (queue.Peek() && depth < 2)
            return DoNextAction(unit, depth + 1, minimal, isStunned);
    }
    */

    // MEMORY FIX TEST
 /*   do {
        basket = queue.Peek();
        if (basket) {
            // NOTE: queue.Pop() deletes basket
            delete queue.Pop();
        }
    } while (basket);*/

    if (time(0) - currentTime > 1) {
        LogAction("too long execution");
    }

    if (!actionExecuted)
        LogAction("no actions executed");
    else
    {
        // H-mover diag (UnstuckTrip row): a watched mover still queued lost this turn to the action that executed.
        bool seen[TortoiseBots::kWatchedActions] = {};
        queue.ForEachName([&seen](std::string const& name)
        {
            int const watched = TortoiseBots::WatchedAction(name);
            if (watched >= 0)
                seen[watched] = true;
        });
        for (std::uint32_t a = 0; a < TortoiseBots::kWatchedActions; ++a)
            if (seen[a])
                ai->NoteMoverOutcome(a, TortoiseBots::RO_PREEMPTED);
    }

    queue.RemoveExpired();

    inDoNextAction = wasInDoNextAction;
    if (!inDoNextAction && reinitPending)
    {
        reinitPending = false;
        Init();
    }

    return actionExecuted;
}

Engine::ActionPrototype& Engine::FindPrototype(std::string const& name)
{
    // The strategy factories build a fresh node on every GetAction() call (and the walk over every strategy
    // and factory costs a map lookup each), so the engine keeps one prototype per name and hands out copies.
    // A null node remembers "no strategy defines a node for this name". The creators are pure functions
    // of the name, so the answer only changes when the attached strategy set does (see ForgetStrategyCaches).
    auto found = actionNodePrototypes.find(name);
    if (found == actionNodePrototypes.end())
    {
        // Action names can come from chat commands: keep the cache bounded.
        if (actionNodePrototypes.size() >= kMaxActionNodePrototypes)
            actionNodePrototypes.clear();

        ActionPrototype prototype;
        for (std::map<std::string, Strategy*>::iterator i = strategies.begin(); i != strategies.end(); i++)
        {
            Strategy* strategy = i->second;
            prototype.node.reset(strategy->GetAction(name));
            if (prototype.node)
            {
                break;
            }
        }

        found = actionNodePrototypes.emplace(name, std::move(prototype)).first;
    }
    return found->second;
}

ActionNode* Engine::CreateActionNode(const std::string& name)
{
    // Every caller either queues the node (Engine::Reset deletes it when the
    // queue drains) or deletes it outright, so the engine must own what it gets
    // back: always a copy, never the prototype. (Handing out a node that a
    // strategy factory kept and then deleting it once double-freed it - issue:
    // .bot action commands killed the world server with heap corruption.)
    ActionPrototype const& prototype = FindPrototype(name);
    if (prototype.node)
        return new ActionNode(*prototype.node);

    return new ActionNode(name);
}

void Engine::ForgetStrategyCaches()
{
    actionNodePrototypes.clear();
    defaultActions.clear();
    defaultActionsKnown = false;
}

// AiPlayerbot.ActionPickCompare 1 (test only): one step that fills the queue. It copies the queue first; the caller does
// the step its way and then again the old way (Old) into the copy; at the end the two queues must be the same.
// Every step starts from the real queue, so steps that all agree make a turn that agrees. Steps do not nest: one
// inside another belongs to it.
struct Engine::PickStep
{
    PickStep(Engine& e, char const* stepName, bool isPass = false) : engine(e), name(stepName), pass(isPass)
    {
        if (e.pickComparing || actionpick::Compare().load(std::memory_order_relaxed) != 1)
            return;
        static uint16_t profSlot = 0;
        turnprof::SectionScope profSection(profSlot, "engine pick compare");
        old = std::make_unique<Queue>();
        e.queue.CopyTo(*old);
        e.pickComparing = true;
    }

    ~PickStep()
    {
        if (!old)
            return;
        static uint16_t profSlot = 0;
        turnprof::SectionScope profSection(profSlot, "engine pick compare");
        engine.pickComparing = false;
        actionpick::Stats& stats = actionpick::TheStats();
        stats.steps.fetch_add(1, std::memory_order_relaxed);
        if (pass)
        {
            int const at = static_cast<int>(engine.state);
            if (at >= 0 && at < actionpick::STATES)
                stats.compared[at].fetch_add(1, std::memory_order_relaxed);
            Player* const bot = engine.ai->GetBot();
            Map* const map = bot ? bot->FindMap() : nullptr;
            if (map && map->IsDungeon())
                stats.comparedDungeon.fetch_add(1, std::memory_order_relaxed);
            else if (bot && bot->HasFlag(PLAYER_FLAGS, PLAYER_FLAGS_RESTING))
                stats.comparedTown.fetch_add(1, std::memory_order_relaxed);
        }
        std::string what;
        bool same = engine.queue.SameAs(*old, what);
        if (same && hasResult && newPushed != oldPushed)
        {
            same = false;
            what = std::string("result new=") + (newPushed ? "1" : "0") + " old=" + (oldPushed ? "1" : "0");
        }
        if (!same)
        {
            stats.differ.fetch_add(1, std::memory_order_relaxed);
            Line(actionpick::KIND_QUEUE, what);
        }
        old->Clear();
    }

    PickStep(PickStep const&) = delete;
    PickStep& operator=(PickStep const&) = delete;

    bool Open() const { return old != nullptr; }

    // The old way of Engine::MultiplyAndPush, into the copy. Owns `actions`, like it. Its rules for the
    // relevance are written out here on purpose, not shared with the new way: a shared mistake would not show.
    void Old(NextAction** actions, float forceRelevance, bool skipPrerequisites, Event const& event, char const* pushType)
    {
        static uint16_t profSlot = 0;
        turnprof::SectionScope profSection(profSlot, "engine pick compare");
        for (int j = 0; actions && actions[j]; j++)
        {
            ActionNode* const node = engine.CreateActionNode(actions[j]->getName());
            // InitializeAction below sets the mark, so look first whether the new way left it right.
            Action* const action = engine.aiObjectContext->GetAction(node->getName());
            if (action && action->IsReaction() != engine.MarksReaction())
            {
                actionpick::TheStats().marks.fetch_add(1, std::memory_order_relaxed);
                Line(actionpick::KIND_MARK, "reaction mark of " + node->getName());
            }
            engine.InitializeAction(node);

            bool shouldPush = false;
            float k = actions[j]->getRelevance();
            if (forceRelevance > 0.0f)
            {
                k = forceRelevance;
            }
            else if (strcmp(pushType, "default") == 0)
            {
                k -= 200.0f;
                shouldPush = true;
            }
            else if (strcmp(pushType, "prereq") == 0 || strcmp(pushType, "alt") == 0 || strcmp(pushType, "again") == 0)
            {
                k = forceRelevance;
                shouldPush = true;
            }
            if (!shouldPush)
                shouldPush = k > 0.0f;

            if (shouldPush)
            {
                old->Push(new ActionBasket(node, k, skipPrerequisites, event));
                oldPushed = true;
            }
            else
                delete node;
        }
        NextAction::destroy(actions);
    }

    void Old(std::vector<NextAction> const& actions, Event const& event, char const* pushType)
    {
        NextAction** const list = new NextAction*[actions.size() + 1];
        size_t index = 0;
        for (NextAction const& action : actions)
            list[index++] = new NextAction(action);
        list[index] = nullptr;
        Old(list, 0.0f, false, event, pushType);
    }

    // What the new way answers its caller (whether it queued anything), to compare with the old way's answer.
    void Result(bool pushed)
    {
        hasResult = true;
        newPushed = pushed;
    }

    // A trigger the pass left out: it must have nothing to say.
    void Skipped(Trigger* trigger)
    {
        if (!old || !trigger->Check())
            return;
        actionpick::TheStats().skippedFired.fetch_add(1, std::memory_order_relaxed);
        Line(actionpick::KIND_TRIGGER, "skipped trigger fires: " + trigger->getName());
    }

private:
    void Line(actionpick::Kind kind, std::string const& what) const
    {
        if (!actionpick::LineDue(kind))
            return;
        Player* const bot = engine.ai->GetBot();
        TB_LOG_BASIC("TortoiseBots: BOTPERF actionPick differ: bot=%s engine=%s step=%s %s", bot ? bot->GetName() : "-",
            BotStateName(engine.state), name, what.c_str());
    }

    Engine& engine;
    char const* const name;
    bool const pass; // a pass over the triggers: counted as one decision
    bool hasResult = false, newPushed = false, oldPushed = false;
    std::unique_ptr<Queue> old;
};

bool Engine::PushOne(NextAction const& next, float forceRelevance, bool skipPrerequisites, Event const& event,
    char const* pushType, bool cache)
{
    actionpick::PushAt const at = actionpick::RelevanceFor(next.getRelevance(), forceRelevance, pushType);

    if (!cache)
    {
        ActionNode* const actionNode = CreateActionNode(next.getName());
        InitializeAction(actionNode);
        if (!at.push)
        {
            delete actionNode;
            return false;
        }
        LogAction("PUSH:%s - %f (%s) src=%s", actionNode->getName().c_str(), at.relevance, pushType, event.getSource().c_str());
        if (queue.Push(new ActionBasket(actionNode, at.relevance, skipPrerequisites, event)))
            ++pickCounts.pushes;
        else
            ++pickCounts.duplicates;
        return true;
    }

    // The node's own name counts, in the queue and for its action: "taunt spell" makes a node named "taunt".
    ActionPrototype* prototype = &FindPrototype(next.getName());
    if (!prototype->action)
    {
        std::string const wanted = prototype->node ? prototype->node->NameRef() : next.getName();
        Action* const found = aiObjectContext->GetAction(wanted);
        prototype = &FindPrototype(next.getName()); // again: GetAction can run an action's constructor
        prototype->action = found;
    }
    Action* const action = prototype->action;
    if (action)
        action->SetReaction(MarksReaction());
    if (!at.push)
        return false;
    std::string const& name = prototype->node ? prototype->node->NameRef() : next.getName();
    if (ActionLogWanted())
        LogAction("PUSH:%s - %f (%s) src=%s", name.c_str(), at.relevance, pushType, event.getSource().c_str());
    if (queue.AskAgain(name, at.relevance, skipPrerequisites, event))
    {
        ++pickCounts.duplicates;
        return true;
    }
    ActionNode* const actionNode = prototype->node ? new ActionNode(*prototype->node) : new ActionNode(name);
    actionNode->setAction(action);
    queue.Push(new ActionBasket(actionNode, at.relevance, skipPrerequisites, event));
    ++pickCounts.pushes;
    return true;
}

bool Engine::MultiplyAndPush(NextAction** actions, float forceRelevance, bool skipPrerequisites, const Event& event, const char* pushType)
{
    bool const cache = PickCache();
    if (cache && (!actions || !actions[0]))
    {
        NextAction::destroy(actions);
        return false;
    }

    PickStep step(*this, pushType);
    NextAction** const oldWay = step.Open() ? NextAction::clone(actions) : nullptr;
    bool pushed = false;
    {
        static uint16_t profSlot = 0;
        turnprof::SectionScope profSection(profSlot, "engine push actions");
        for (int j = 0; actions && actions[j]; j++)
            if (PushOne(*actions[j], forceRelevance, skipPrerequisites, event, pushType, cache))
                pushed = true;
        NextAction::destroy(actions);
    }
    if (step.Open())
    {
        step.Old(oldWay, forceRelevance, skipPrerequisites, event, pushType);
        step.Result(pushed);
    }
    return pushed;
}

void Engine::PushHandlers(TriggerNode* node, Event const& event)
{
    NextAction* const* const own = node->OwnHandlers();
    if (own && own[0])
    {
        bool const cache = PickCache();
        static uint16_t profSlot = 0;
        turnprof::SectionScope profSection(profSlot, "engine push actions");
        for (int j = 0; own[j]; j++)
            PushOne(*own[j], 0.0f, false, event, "trigger", cache);
    }
    if (NextAction** const more = node->getTrigger()->getHandlers())
        MultiplyAndPush(more, 0.0f, false, event, "trigger");
}

bool Engine::MultiplyAndPush(const std::vector<NextAction>& actions, float forceRelevance,
                             bool skipPrerequisites, const Event& event, const char* pushType)
{
    NextAction** compatibleActions = new NextAction*[actions.size() + 1];
    size_t index = 0;
    for (const NextAction& action : actions)
        compatibleActions[index++] = new NextAction(action);

    compatibleActions[index] = NULL;
    return MultiplyAndPush(compatibleActions, forceRelevance, skipPrerequisites, event, pushType);
}

ActionResult Engine::ExecuteAction(const std::string& name, Event& event)
{
    ActionResult actionResult = ACTION_RESULT_UNKNOWN;
    ActionNode* actionNode = CreateActionNode(name);
    if (actionNode)
    {
        // E2E green: PerformanceMonitor stub
        Action* action = InitializeAction(actionNode);
        if (action)
        {
            // Issue #84: an explicit command acts without delay, even when
            // the same background action is backing off. No backoff gate on
            // this path by design.
            ClearActionFailures(action, event);
            // E2E green: PerformanceMonitor stub
            bool isUseful = action->isUseful();
// E2E green: pmo stub

            if (isUseful)
            {
                // E2E green: PerformanceMonitor stub
                bool isPossible = action->isPossible();
// E2E green: pmo stub

                if (isPossible)
                {
                    action->MakeVerbose(event.getOwner() != nullptr);
                    // E2E green: PerformanceMonitor stub
                    bool executionResult = ListenAndExecute(action, event);
// E2E green: pmo stub

                    MultiplyAndPush(action->getContinuers(), 0.0f, false, event, "default");
                    actionResult = executionResult ? ACTION_RESULT_OK : ACTION_RESULT_FAILED;
                    botdiag::CountAction(ai->GetBot() ? ai->GetBot()->GetClass() : 0, action->getName().c_str(), executionResult);
                }
                else
                {
                    actionResult = ACTION_RESULT_IMPOSSIBLE;
                    botdiag::CountAction(ai->GetBot() ? ai->GetBot()->GetClass() : 0, action->getName().c_str(), false);
                }
            }
            else
            {
                actionResult = ACTION_RESULT_USELESS;
            }
        }
        delete actionNode;
    }

    return actionResult;
}

bool Engine::QueueAction(const std::string& name, float relevance, const Event& event)
{
    ActionNode* actionNode = CreateActionNode(name);
    if (!actionNode)
        return false;

    if (!InitializeAction(actionNode))
    {
        delete actionNode;
        return false;
    }

    queue.Push(new ActionBasket(actionNode, relevance, false, event));
    return true;
}

bool Engine::CanExecuteAction(const std::string& name, bool isUseful, bool isPossible)
{
    bool result = true;
    ActionNode* actionNode = CreateActionNode(name);
    if (actionNode)
    {
        Action* action = InitializeAction(actionNode);
        if (action)
        {
            if (isUseful)
            {
                result &= action->isUseful();
            }

            if (isPossible)
            {
                result &= action->isPossible();
            }
        }

        delete actionNode;
    }

    return result;
}

void Engine::addStrategy(const std::string& name)
{
    std::string const signatureBefore = StrategySignature();

    // The second argument means "rebuild now", and initMode means the opposite
    // - hold rebuilds back until the bulk change is done - so passing one as
    // the other had it exactly backwards. Neither removal needs its own
    // rebuild: they belong to this add, which rebuilds once at the end.
    removeStrategy(name, false);

    Strategy* strategy = aiObjectContext->GetStrategy(name);
    if (strategy)
    {
        std::set<std::string> siblings = aiObjectContext->GetSiblingStrategy(name);
        for (std::set<std::string>::iterator i = siblings.begin(); i != siblings.end(); i++)
        {
            removeStrategy(*i, false);
        }

        LogAction("S:+%s", strategy->getName().c_str());
        strategies[strategy->getName()] = strategy;
        ForgetStrategyCaches();
        strategy->OnStrategyAdded(state);
    }

    // Init() empties the action queue, so only pay it when the strategy set
    // actually moved. Re-adding a strategy the engine already carries used to
    // wipe the queue for nothing.
    if (!initMode && StrategySignature() != signatureBefore)
    {
        Init();
    }
}

void Engine::addStrategies(std::string first, ...)
{
	addStrategy(first);

	va_list vl;
	va_start(vl, first);

	const char* cur;
	do
	{
		cur = va_arg(vl, const char*);
		if (cur)
			addStrategy(cur);
	}
	while (cur);

	va_end(vl);
}

bool Engine::removeStrategy(const std::string& name, bool init)
{
    std::map<std::string, Strategy*>::iterator i = strategies.find(name);
    if (i == strategies.end())
        return false;

    LogAction("S:-%s", name.c_str());
    i->second->OnStrategyRemoved(state);
    strategies.erase(i);
    ForgetStrategyCaches();

    if (init)
    {
        Init();
    }

    return true;
}

void Engine::removeAllStrategies()
{
    strategies.clear();
    ForgetStrategyCaches();
    Init();
}

void Engine::toggleStrategy(const std::string& name)
{
    if (!removeStrategy(name, !initMode))
        addStrategy(name);
}

bool Engine::HasStrategy(const std::string& name)
{
    return strategies.find(name) != strategies.end();
}

Strategy* Engine::GetStrategy(const std::string& name) const
{
    auto i = strategies.find(name);
    if (i != strategies.end())
    {
        return i->second;
    }

    return nullptr;
}

void Engine::ProcessTriggers(bool minimal)
{
    static uint16_t profSlot = 0;
    turnprof::SectionScope profSection(profSlot, "engine triggers");

    PickStep step(*this, "triggers", true);
    bool const skipTriggers = actionpick::SkipTriggers().load(std::memory_order_relaxed) != 0;
    // Asked at most once per pass, by the first buff trigger that has a check interval
    // (see Trigger::needCheck).
    int rebuffBypass = -1;
    // Turn profile: how many triggers a pass walks, how many of them are checked and how many
    // fire. A list of what is due can only save the walked ones that are not checked.
    uint32 profWalked = 0, profChecked = 0, profFired = 0;
    for (std::list<TriggerNode*>::iterator i = triggers.begin(); i != triggers.end(); i++)
    {
        TriggerNode* node = *i;
        if (!node)
            continue;

        Trigger* trigger = node->getTrigger();
        if (!trigger)
        {
            trigger = aiObjectContext->GetTrigger(node->getName());
            node->setTrigger(trigger);
        }
        if (!trigger)
            continue;
        ++profWalked;

        // No event has set it, so its Check() would return nothing and do nothing.
        if (skipTriggers && node->FiresOnlyOnEvent() && !trigger->IsAlreadyTriggered())
        {
            ++pickCounts.skipped;
            step.Skipped(trigger);
            continue;
        }

        if (trigger->IsAlreadyTriggered() || trigger->needCheck(rebuffBypass))
        {
            if (minimal && node->getFirstRelevance() < 100)
                continue;
            ++profChecked;
            // E2E green: PerformanceMonitor stub
            Event event = [trigger]()
            {
                // The generic value trigger is named "val" until its first check, so every value it asks
                // for would share one profile line (27 us a pass in the run of 2026-12-14 10:49). Name the
                // line by the value instead. Profile only: the trigger's own name is not touched.
                if (turnprof::Active() && !trigger->turnProfSlot)
                {
                    Qualified* qualified = dynamic_cast<Qualified*>(trigger);
                    if (qualified && !qualified->getQualifier().empty() && trigger->getName() == "val")
                        trigger->turnProfSlot = turnprof::Resolve(turnprof::KIND_TRIGGER, "val " + qualified->getQualifier());
                }
                turnprof::ObjectScope profile(trigger, turnprof::KIND_TRIGGER);
                return trigger->Check();
            }();

#ifdef PLAYERBOT_ELUNA
            // used by eluna
            if (Eluna* e = ai->GetBot()->GetEluna())
                e->OnTriggerCheck(ai, trigger->getName(), !event ? false : true);
#endif

            if (!event)
                continue;
            ++profFired;

            // Force-rebuff mark on fire (donor Engine.cpp:488-489): a buff
            // trigger that produced an event this tick counts as proposed
            // buff work. BuffTrigger::IsActive deliberately does NOT mark —
            // subclasses add post-gates (greater-aura vetoes) after it that
            // can still refuse, and a mark there would veto heals / hold the
            // ready reply with no work queued. Window read mirrors the
            // IsActive gate (OOC + pending); the tick-start roll clears it.
            if (trigger->IsBuffTrigger() && !trigger->IsDebuffTrigger() && ai->GetBot() && !ai->GetBot()->IsInCombat())
            {
                uint32 beginMs = aiObjectContext->GetValue<int32>("manual int", "force rebuff begin ms")->Get();
                if (beginMs && ai::ForceRebuffPending(beginMs, WorldTimer::getMSTime()))
                    aiObjectContext->GetValue<bool>("manual bool", "force rebuff buff proposed")->Set(true);
            }
            if (pickTimer)
                pickTimer->Fired(node, event);
            if (skipTriggers)
                PushHandlers(node, event);
            else
                MultiplyAndPush(node->getHandlers(), 0.0f, false, event, "trigger");
            if (step.Open())
                step.Old(node->getHandlers(), 0.0f, false, event, "trigger");
            LogAction("T:%s src=%s", trigger->getName().c_str(), event.getSource().c_str());
        }
    }

    actionpick::Flush(pickCounts);

    // Turn profile: the second walk over all triggers on its own line. "engine triggers" stayed
    // at 29 us a pass with about 37 checks, so most of it is walking triggers that are not
    // checked; this walk touches each of them once more and shows what one such touch costs.
    if (turnprof::Active())
    {
        static uint16_t profWalkedSlot = 0, profCheckedSlot = 0, profFiredSlot = 0;
        turnprof::AddCount(profWalkedSlot, "count triggers walked", profWalked);
        turnprof::AddCount(profCheckedSlot, "count triggers checked", profChecked);
        turnprof::AddCount(profFiredSlot, "count triggers fired", profFired);
    }
    static uint16_t profResetSlot = 0;
    turnprof::SectionScope profReset(profResetSlot, "engine triggers reset");
    for (std::list<TriggerNode*>::iterator i = triggers.begin(); i != triggers.end(); i++)
    {
        Trigger* trigger = (*i)->getTrigger();
        if (trigger) trigger->Reset();
    }
}

void Engine::PushDefaultActions()
{
    static uint16_t profSlot = 0;
    turnprof::SectionScope profSection(profSlot, "engine default actions");
    if (!PickCache())
    {
        for (std::map<std::string, Strategy*>::iterator i = strategies.begin(); i != strategies.end(); i++)
        {
            Strategy* strategy = i->second;
            MultiplyAndPush(strategy->getDefaultActions(state), 0.0f, false, Event(), "default");
            MultiplyAndPush(strategy->getDefaultActions(), 0.0f, false, Event(), "default");
        }
        return;
    }

    if (!defaultActionsKnown)
    {
        defaultActions.clear();
        for (auto const& entry : strategies)
        {
            NextAction** const forState = entry.second->getDefaultActions(state);
            for (int j = 0; forState && forState[j]; j++)
                defaultActions.push_back(*forState[j]);
            NextAction::destroy(forState);
            for (NextAction const& action : entry.second->getDefaultActions())
                defaultActions.push_back(action);
        }
        defaultActionsKnown = true;
    }

    PickStep step(*this, "defaults");
    Event const none;
    if (!defaultActions.empty())
    {
        static uint16_t profPushSlot = 0;
        turnprof::SectionScope profPush(profPushSlot, "engine push actions");
        for (NextAction const& action : defaultActions)
            PushOne(action, 0.0f, false, none, "default", true);
    }
    if (step.Open())
    {
        for (auto const& entry : strategies)
        {
            step.Old(entry.second->getDefaultActions(state), 0.0f, false, none, "default");
            step.Old(entry.second->getDefaultActions(), none, "default");
        }
    }
}

std::string Engine::ListStrategies()
{
    std::string s;
    if (strategies.empty())
        return s;

    for (std::map<std::string, Strategy*>::iterator i = strategies.begin(); i != strategies.end(); i++)
    {
        s.append(i->first);
        s.append(", ");
    }
    return s.substr(0, s.length() - 2);
}

std::list<std::string_view> Engine::GetStrategies()
{
    std::list<std::string_view> result;
    for (const auto& strategy : strategies)
    {
        result.push_back(strategy.first);
    }
    return result;
}

void Engine::PushAgain(ActionNode* actionNode, float relevance, const Event& event)
{
    NextAction** nextAction = new NextAction*[2];
    nextAction[0] = new NextAction(actionNode->getName(), relevance);
    nextAction[1] = NULL;
    MultiplyAndPush(nextAction, relevance, true, event, "again");
    delete actionNode;
}

bool Engine::ContainsStrategy(StrategyType type)
{
	for (std::map<std::string, Strategy*>::iterator i = strategies.begin(); i != strategies.end(); i++)
	{
		Strategy* strategy = i->second;
		if (strategy->GetType() & type)
			return true;
	}
	return false;
}

Action* Engine::InitializeAction(ActionNode* actionNode)
{
    Action* action = actionNode->getAction();
    if (!action)
    {
        action = aiObjectContext->GetAction(actionNode->getName());
        actionNode->setAction(action);
    }

    if (action)
    {
        action->SetReaction(false);
    }

    return action;
}

bool Engine::ListenAndExecute(Action* action, Event& event)
{
    bool actionExecuted = false;
    uint32 turnWaitMs = 0; // AiPlayerbot.AsyncMovePlanWaitMs: a move that waits for its route asks for this turn's wait
    Action* prevExecutedAction = lastExecutedAction;
    std::string lastActionName = prevExecutedAction ? prevExecutedAction->getName() : "";
    if (actionExecutionListeners.Before(action, event))
    {
        ai->SetLastEvent(event);
        if (sPlayerbotAIConfig.CanLogAction(ai, action->getName(), true, lastActionName))
        {
            sLog.outString("TortoiseBots AI: Engine executing Action=%s Trigger=%s bot=%s",
            action->getName().c_str(), event.getSource().c_str(), ai->GetBot()->GetName());
        }
        if (SerialOnlyDeferral(ai, action))
            actionExecuted = false; // W-b: a direct run (ExecuteAction, DoSpecificAction) does not run it in the phase
        else if (actionExecutionListeners.AllowExecution(action, event))
        {
            turnprof::ObjectScope profile(action, turnprof::KIND_ACTION);
            std::uint64_t const executeStartUs = slowturn::NowUs();
            ai->NoteActionRun(action); // planner diag: the UnstuckTrip row's last 3 actions
            asyncplan::TurnWaitMs() = 0; // nothing left over from an action run without the engine
            actionExecuted = action->Execute(event);
            turnWaitMs = asyncplan::TakeTurnWaitMs();
            std::uint64_t const executeUs = slowturn::NowUs() - executeStartUs;
            slowturn::TurnNote& slowNote = slowturn::Current();
            if (executeUs > slowNote.slowActionUs)
            {
                slowNote.slowActionUs = executeUs;
                slowNote.slowAction = action->getName();
            }
        }
        else
            actionExecuted = true;
        if (actionExecuted)
        {
            ai->SetActionDuration(action);
            if (turnWaitMs)
            {
                ai->SetActionDuration(turnWaitMs);
                asyncplan::TheStats().waitSet.fetch_add(1, std::memory_order_relaxed);
            }
            lastExecutedAction = action;
            lastExecutedTrigger = event.getSource();
        }
    }

    if (sPlayerbotAIConfig.CanLogAction(ai, action->getName(), true, lastActionName))
    {
        std::ostringstream out;
        out << "do: ";
        out << action->getName();
        if (actionExecuted)
            out << " 1 (";
        else
            out << " 0 (";

        out << std::fixed << std::setprecision(2);
        out << action->getRelevance() << ")";

        if(!event.getSource().empty())
            out << " [" << event.getSource() << "]";

        if (actionExecuted)
        {
            const uint32 actionDuration = action->GetDuration();
            if (actionDuration > 0)
            {
                out << " (duration: " << ((float)actionDuration / static_cast<float>(IN_MILLISECONDS)) << "s)";
            }
        }

        if (ai->GetMaster())
        {
            ai->TellPlayerNoFacing(ai->GetMaster(), out, PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, true, false);
        }
        else
        {
            ai->GetBot()->Say(out.str(), (ai->GetBot()->GetTeam() == ALLIANCE ? LANG_COMMON : LANG_ORCISH));
        }
    }

    if (ai->HasStrategy("debug threat", BotState::BOT_STATE_NON_COMBAT))
    {
        std::ostringstream out;
        AiObjectContext* context = ai->GetAiObjectContext();

        float deltaThreat = LOG_AI_VALUE(float, "my threat::current target")->GetDelta(5.0f);

        float currentThreat = AI_VALUE2(float, "my threat", "current target");
        float tankThreat = AI_VALUE2(float, "tank threat", "current target");
        float relThreat = AI_VALUE2(uint8, "threat", "current target");

        out << "threat: " << int32(currentThreat)<< "+" << int32(deltaThreat) << " / " << int32(tankThreat) << " ||| " << relThreat;

        ai->TellPlayerNoFacing(ai->GetMaster(), out);
    }

    actionExecuted = actionExecutionListeners.OverrideResult(action, actionExecuted, event);
    actionExecutionListeners.After(action, actionExecuted, event);
    return actionExecuted;
}

// LogAction is called for every queued action, fired trigger and executed action: 11,000
// times a second with 1000 pool bots, 2.9% of all bot time (profile of 2026-12-14 04:32),
// nearly always for nobody. The line is wanted when one of these can read it:
//  - detail lines are written somewhere: the bot log file is open, or the server's detail log
//    level is on,
//  - something asked for lastAction in the last minute: PlayerbotAI::ArmActionLog. That is the
//    "action" debug command and a run trace, which samples its bots every 500 ms and so keeps
//    them armed for as long as it runs (its first sample of a bot is empty),
//  - the bot has a real player as master: the bots a person watches,
//  - the bot's own action log file is open (AiPlayerbot.EnableActionLog and its scope).
// A change in any of these is seen at the bot's next turn.
bool Engine::ComputeActionLogWanted(uint32 nowMs) const
{
    // Not sLog.HasLogLevelOrHigher: in the bot module sLog is BotLog, whose answer is always
    // yes, so the first form of this gate let every line through (run V, 2026-12-14 06:19:
    // 2.4 million lines built out of 2.4 million).
    if (sLog.DetailWanted())
        return true;

    if (ai->ActionLogArmed(nowMs))
        return true;

    if (ai->HasRealPlayerMaster())
        return true;

    return ai::botdiag::IsActionLogEnabled() && ai::botdiag::BotActionLog::GetHandle(ai) != nullptr;
}

bool Engine::ActionLogWanted()
{
    if (pickTimedCache >= 0)
        return false;

    // The answer is kept for the rest of the bot's turn: this runs for every line, about 18
    // times a turn, so the test between turns is two loads and a compare, with no clock read.
    // (The first form read the clock on every line; run U, 2026-12-14 05:42, showed the line
    // no cheaper with it than without the gate.)
    uint32 const turn = ai->UpdateTick();
    if (!actionLogRecheck && turn == actionLogCheckedTurn)
        return actionLogOn;

    actionLogRecheck = false;
    actionLogCheckedTurn = turn;

    // Turn profile: how often the answer is worked out again, and what that costs.
    static uint16_t profSlot = 0;
    turnprof::SectionScope profSection(profSlot, "engine log action check");

    bool const wanted = ComputeActionLogWanted(WorldTimer::getMSTime());
    // lastAction holds text only while the log is on, so a reader never gets the history of
    // an earlier period presented as current.
    if (wanted != actionLogOn)
        lastAction.clear();

    actionLogOn = wanted;
    return wanted;
}

std::string Engine::GetLastAction()
{
    uint32 const nowMs = WorldTimer::getMSTime();
    // Not recording until now (this engine may also have been idle while its bot's arming
    // ran out): what is left is old.
    if (!actionLogOn || !ComputeActionLogWanted(nowMs))
    {
        lastAction.clear();
        actionLogOn = false;
    }

    ai->ArmActionLog();
    actionLogRecheck = true;
    return lastAction;
}

void Engine::LogAction(const char* format, ...)
{
    // Turn profile: this formats a line and appends it to lastAction on every queued action,
    // fired trigger and executed action, whether or not any log is on.
    static uint16_t profSlot = 0;
    turnprof::SectionScope profSection(profSlot, "engine log action");

    if (!ActionLogWanted())
        return;

    // Turn profile: the lines that are really built. Run U (2026-12-14 05:42) showed the
    // section above no cheaper with the gate than without it; this and the check section
    // say whether the gate lets lines through or the rest is the cost of timing a call.
    static uint16_t profBuildSlot = 0;
    turnprof::SectionScope profBuildSection(profBuildSlot, "engine log action build");

    char buf[1024];

    va_list ap;
    va_start(ap, format);
    vsnprintf(buf, sizeof(buf), format, ap);
    va_end(ap);
    lastAction += "|";
    lastAction += buf;
    if (lastAction.size() > 512)
    {
        lastAction = lastAction.substr(512);
        size_t pos = lastAction.find("|");
        lastAction = (pos == std::string::npos ? "" : lastAction.substr(pos));
    }

    Player* bot = ai->GetBot();
    if (sPlayerbotAIConfig.logInGroupOnly && !bot->GetGroup())
        return;

    sLog.outDetail( "%s %s", bot->GetName(), buf);

    // BotActionLog tee: every PUSH/A/Tick line also lands in the bot's
    // per-bot file under logs/bots/ when AiPlayerbot.EnableActionLog=1.
    // Tag heuristic extracts the first colon-prefix from `buf` so the
    // per-bot log gets useful tags (PUSH / A / T / etc.) instead of
    // a single "ACTION".
    const char* tag = "ENGINE";
    if (strncmp(buf, "PUSH:", 5) == 0)             tag = "PUSH";
    else if (strncmp(buf, "A:", 2) == 0)           tag = "ACTION";
    else if (strncmp(buf, "T:", 2) == 0)           tag = "TRIGGER_REASON";
    else if (strncmp(buf, "--- AI Tick", 11) == 0) tag = "TICK";
    else if (strncmp(buf, "no actions", 10) == 0)  tag = "NO_ACTION";
    ai::botdiag::BotActionLog::Write(ai, tag, "%s", buf);
}

void Engine::ChangeStrategy(const std::string& names)
{
    std::vector<std::string> splitted = split(names, ',');

    // Each entry would otherwise rebuild every strategy's triggers, although
    // only the set left at the end matters. Hold the rebuilds back for the
    // whole list and do one afterwards - the same thing
    // PlayerbotAI::ResetStrategies does around its bulk change.
    std::string const signatureBefore = StrategySignature();

    bool const wasInitMode = initMode;
    initMode = true;

    for (std::vector<std::string>::iterator i = splitted.begin(); i != splitted.end(); i++)
    {
        const char* name = i->c_str();
        switch (name[0])
        {
            case '+':
            {
                addStrategy(name+1);
                break;
            }
            case '-':
            {
                removeStrategy(name+1, false);
                break;
            }
            case '~':
            {
                toggleStrategy(name+1);
                break;
            }
        }
    }

    initMode = wasInitMode;

    // Caller is in a bulk change of its own - it will rebuild when it is done.
    //
    // The signature guard is what keeps a no-op change cheap. Init() calls
    // Reset(), which drains `queue` outright - so a ChangeStrategy issued from
    // inside an action's Execute() destroys every basket DoNextAction has not
    // popped yet, and the do-while at :326 exits on a null Peek(). BGTactics
    // fires exactly that: `ai->ChangeStrategy("-buff", BOT_STATE_NON_COMBAT)`
    // (BattleGroundTactics.cpp:2716-2718) on every tick of a battleground in
    // progress, whether or not "buff" is still attached. In WSG that ran on the
    // relevance-70 `bg check flag` action and killed the rest of the tick, so
    // `bg move to objective` at relevance 1.0 was queued 23,908 times and
    // popped none.
    if (!initMode && StrategySignature() != signatureBefore)
        Init();
}

std::string Engine::StrategySignature() const
{
    // strategies is an ordered map, so equal sets give equal strings.
    std::string signature;
    for (std::map<std::string, Strategy*>::const_iterator i = strategies.begin(); i != strategies.end(); ++i)
    {
        signature += i->first;
        signature += "|";
    }

    return signature;
}

void Engine::PrintStrategies(Player* requester, const std::string& engineType)
{
    std::string engineStrategies = engineType;
    engineStrategies.append(" Strategies: ");
    engineStrategies.append(ListStrategies());
    ai->TellPlayer(requester, engineStrategies, PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, true, true);
}

void Engine::LogValues()
{
    Player* bot = ai->GetBot();
    if (sPlayerbotAIConfig.logInGroupOnly && !bot->GetGroup())
        return;

    std::string text = ai->GetAiObjectContext()->FormatValues();
    sLog.outDebug( "Values for %s: %s", bot->GetName(), text.c_str());
}
