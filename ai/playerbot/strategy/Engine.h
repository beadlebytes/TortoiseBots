#pragma once

#include <memory>
#include <unordered_map>

#include "Action.h"
#include "ActionFailureBackoff.h"
#include "Queue.h"
#include "Trigger.h"
#include "Multiplier.h"
#include "AiObjectContext.h"
#include "Strategy.h"
#include "playerbot/BotState.h"
#include "playerbot/policy/engine/ActionPickPolicy.h"

namespace ai
{
    // How one pass of the engine's action loop ended for one action; reported
    // to the listeners through ActionExecutionListener::Outcome.
    enum class ActionOutcome
    {
        Ok,         // executed
        Failed,     // possible, ran, returned false
        Impossible, // isPossible() said no
        Useless,    // isUseful() said no
        Prereq,     // its prerequisites were queued first
        Vetoed,     // a multiplier zeroed its relevance
        Backoff     // the failure backoff dropped it
    };

    class ActionExecutionListener
    {
    public:
        virtual bool Before(Action* action, const Event& event) = 0;
        virtual bool AllowExecution(Action* action, const Event& event) = 0;
        virtual void After(Action* action, bool executed, const Event& event) = 0;
        virtual bool OverrideResult(Action* action, bool executed, const Event& event) = 0;
        // Optional: the outcome of every action the loop took out of the queue
        // (run trace, runtime/RunTrace.cpp). Not called for actions run outside
        // the loop. Default: nothing.
        virtual void Outcome(Action* action, ActionOutcome outcome, const Event& event, float baseRelevance, float relevance) {}
        virtual ~ActionExecutionListener() {};
    };

    // -----------------------------------------------------------------------------------------------------------------------

    class ActionExecutionListeners : public ActionExecutionListener
    {
    public:
        virtual ~ActionExecutionListeners() override;

    // ActionExecutionListener
    public:
        virtual bool Before(Action* action, const Event& event) override;
        virtual bool AllowExecution(Action* action, const Event& event) override;
        virtual void After(Action* action, bool executed, const Event& event) override;
        virtual bool OverrideResult(Action* action, bool executed, const Event& event) override;
        virtual void Outcome(Action* action, ActionOutcome outcome, const Event& event, float baseRelevance, float relevance) override;

    public:
        template<class T>
        bool Has() const
        {
            for (ActionExecutionListener* listener : listeners)
                if (dynamic_cast<T*>(listener))
                    return true;
            return false;
        }
        void Add(ActionExecutionListener* listener)
        {
            listeners.push_back(listener);
        }
        void Remove(ActionExecutionListener* listener)
        {
            listeners.remove(listener);
        }
        // Removes and deletes every listener of type T (they are owned here).
        // Not from inside a listener call: the list is being walked then.
        template<class T>
        void RemoveAll()
        {
            for (auto it = listeners.begin(); it != listeners.end();)
            {
                if (T* listener = dynamic_cast<T*>(*it))
                {
                    it = listeners.erase(it);
                    delete listener;
                }
                else
                    ++it;
            }
        }

    private:
        std::list<ActionExecutionListener*> listeners;
    };

    // -----------------------------------------------------------------------------------------------------------------------

    enum ActionResult
    {
        ACTION_RESULT_UNKNOWN,
        ACTION_RESULT_OK,
        ACTION_RESULT_IMPOSSIBLE,
        ACTION_RESULT_USELESS,
        ACTION_RESULT_FAILED
    };

    class Engine : public PlayerbotAIAware
    {
    public:
        Engine(PlayerbotAI* ai, AiObjectContext *factory, BotState state);

	    void Init();
        void addStrategy(const std::string& name);
		void addStrategies(std::string first, ...);
        bool removeStrategy(const std::string& name, bool init = true);
        bool HasStrategy(const std::string& name);
        Strategy* GetStrategy(const std::string& name) const;
        void removeAllStrategies();
        void toggleStrategy(const std::string& name);
        std::string ListStrategies();
        std::list<std::string_view> GetStrategies();
		bool ContainsStrategy(StrategyType type);
		void ChangeStrategy(const std::string& names);
		void PrintStrategies(Player* requester, const std::string& engineType);
        // The engine's recent PUSH/A/T lines, joined. The text is only built while something can
        // read it (see ActionLogWanted); asking here arms the bot for a minute. Empty when the
        // log was off until this call: ask again.
        std::string GetLastAction();
        // The newest action the engine gave a verdict on, as parts (the remote commander's feed reads these
        // instead of cutting the joined lastAction text). Result letter: O ok, F failed, I impossible,
        // U useless, P prerequisites queued first, V dropped before running (veto or failure backoff),
        // '-' none yet. castFail is the SpellCastResult of the last failed cast check made while the action
        // was judged (0 = none or not a cast).
        char const* GetLastOutcomeName() const { return lastOutcomeName; }
        char GetLastOutcomeResult() const { return lastOutcomeResult; }
        uint32 GetLastOutcomeCastFail() const { return lastOutcomeCastFail; }
        const Action* GetLastExecutedAction() const { return lastExecutedAction; }
        std::string const& GetLastExecutedTrigger() const { return lastExecutedTrigger; }
        BotState GetState() const { return state; }
        // Why trace (runtime/WhyTrace.cpp): whether an attached strategy still
        // defines an action name.
        bool HasActionNode(std::string const& name) const
        {
            auto it = actionNodePrototypes.find(name);
            return it != actionNodePrototypes.end() && it->second.node != nullptr;
        }

    public:
	    virtual bool DoNextAction(Unit*, int depth, bool minimal, bool isStunned);
	    ActionResult ExecuteAction(const std::string& name, Event& event);
        // Queue a named mature action on this engine so its normal
        // prerequisite/continuation chain runs on the next AI tick. This is
        // intentionally a thin queue entry, not a second movement/combat path.
        bool QueueAction(const std::string& name, float relevance, const Event& event);
        bool CanExecuteAction(const std::string& name, bool isUseful = true, bool isPossible = true);

    public:
        void AddActionExecutionListener(ActionExecutionListener* listener)
        {
            actionExecutionListeners.Add(listener);
        }
        void removeActionExecutionListener(ActionExecutionListener* listener)
        {
            actionExecutionListeners.Remove(listener);
        }
        template<class T>
        bool HasActionExecutionListener() const
        {
            return actionExecutionListeners.Has<T>();
        }
        template<class T>
        void RemoveActionExecutionListeners()
        {
            actionExecutionListeners.RemoveAll<T>();
        }

    public:
	    virtual ~Engine(void);

    protected:
        bool MultiplyAndPush(NextAction** actions, float forceRelevance, bool skipPrerequisites, const Event& event, const char* pushType);
        bool MultiplyAndPush(const std::vector<NextAction>& actions, float forceRelevance, bool skipPrerequisites, const Event& event, const char* pushType);
        bool Reset();
        void ProcessTriggers(bool minimal);
        void PushDefaultActions();
        void PushAgain(ActionNode* actionNode, float relevance, const Event& event);
        ActionNode* CreateActionNode(const std::string& name);
        // What InitializeAction marks an action with (Action::SetReaction).
        virtual bool MarksReaction() const { return false; }
        virtual Action* InitializeAction(ActionNode* actionNode);
        virtual bool ListenAndExecute(Action* action, Event& event);
        // Issue #84: bounded failure backoff + transition invalidation.
        // Only autonomous background work is throttled; owner commands,
        // reactions and combat go through untouched (AllowBackgroundRetry).
        bool AllowBackgroundRetry(Action* action, Event& event) const;
        std::string FailureKey(Action* action, Event& event, ActionResult result) const;
        bool IsFailureBackedOff(Action* action, Event& event) const;
        void RecordFailure(Action* action, Event& event, ActionResult result);
        void ClearActionFailures(Action* action, Event& event);
        void RefreshFailureContext();
        // Pop and delete every queued node without touching strategies,
        // triggers or multipliers (no Reset()/Init() interplay).
        void DrainQueue();

    private:
        struct ActionPrototype
        {
            std::unique_ptr<ActionNode> node; // null: no strategy defines a node for this name
            // The context's action for it (under the node's own name, if there is a node), once it was found
            // (AiPlayerbot.ActionPickCache). Never stale: the context keeps an action until the bot's AI goes, which
            // deletes its engines first, and a name that has an action never gets another. "Not found" is not
            // remembered, that can change.
            Action* action = nullptr;
        };
        ActionPrototype& FindPrototype(std::string const& name);
        // Whatever was worked out from `strategies`: call on every change of it.
        void ForgetStrategyCaches();
        // Queues one action that a trigger, default, prerequisite... list names. True when it was pushed or merged.
        bool PushOne(NextAction const& next, float forceRelevance, bool skipPrerequisites, Event const& event,
            char const* pushType, bool cache);
        // A fired trigger's actions, straight from its own list (AiPlayerbot.ActionPickSkipTriggers).
        void PushHandlers(TriggerNode* node, Event const& event);
        struct PickStep;  // AiPlayerbot.ActionPickCompare 1, Engine.cpp
        struct PickTimer; // AiPlayerbot.ActionPickCompare 2, Engine.cpp
        // AiPlayerbot.ActionPickCache, or the way a PickTimer is timing.
        bool PickCache() const
        {
            return pickTimedCache < 0 ? actionpick::Cache().load(std::memory_order_relaxed) != 0 : pickTimedCache != 0;
        }

        void LogAction(const char* format, ...);
        // Whether LogAction should build its line at all. Worked out once per bot turn.
        bool ActionLogWanted();
        bool ComputeActionLogWanted(uint32 nowMs) const;
        void LogValues();
        // Ordered join of the currently attached strategy names. A strategy
        // change that leaves this unchanged is a no-op and must not call
        // Init(), because Init() -> Reset() empties the action queue.
        std::string StrategySignature() const;

    protected:
	    Queue queue;
	    std::list<TriggerNode*> triggers;
        std::list<Multiplier*> multipliers;
        AiObjectContext* aiObjectContext;
        std::map<std::string, Strategy*> strategies;
        // One ActionNode prototype per action name (null node = no strategy node), copied by CreateActionNode.
        // Per engine, only the thread that runs the bot; cleared whenever `strategies` changes.
        static constexpr size_t kMaxActionNodePrototypes = 1024;
        std::unordered_map<std::string, ActionPrototype> actionNodePrototypes;
        // The default actions of all strategies in their order (AiPlayerbot.ActionPickCache). Every strategy names
        // a fixed list, so this only changes with `strategies`.
        std::vector<NextAction> defaultActions;
        bool defaultActionsKnown = false;
        actionpick::Counts pickCounts;
        bool pickComparing = false; // a PickStep is open
        PickTimer* pickTimer = nullptr; // set while it notes what this turn's triggers fired
        int8_t pickTimedCache = -1;     // 0 or 1 while a PickTimer times a way: no log lines then
        float lastRelevance;
        std::string lastAction;
        bool actionLogOn = false;
        uint32 actionLogCheckedTurn = 0; // the bot turn (PlayerbotAI::UpdateTick) the answer is from
        bool actionLogRecheck = true;    // look again at the next line, whatever the turn
        char lastOutcomeName[24] = {0};
        char lastOutcomeResult = '-';
        uint32 lastOutcomeCastFail = 0;
        void NoteOutcome(Action* action, char result, bool zeroed = false);
        ActionExecutionListeners actionExecutionListeners;
        BotState state;
        Action* lastExecutedAction;
        std::string lastExecutedTrigger; // event source of lastExecutedAction
        bool inDoNextAction = false;
        bool reinitPending = false;
        // Issue #84 state. Per-engine failure memory plus the transition
        // tracker used to invalidate stale work on arrival (any map).
        ActionFailureBackoff actionFailures;
        TransitionTracker transitions;
        float failX = 0.0f, failY = 0.0f, failZ = 0.0f;
        uint32_t failMoney = 0, failHealth = 0, failMana = 0;

    public:
        bool initMode = true;
    };
}
