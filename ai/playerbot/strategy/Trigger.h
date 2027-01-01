#pragma once
#include <initializer_list>
#include "Event.h"
#include "Value.h"
#include "AiObject.h"

class Unit;

namespace ai
{
    class NextAction;
    template<class T> class Value;
}

namespace ai
{
    class Trigger : public AiNamedObject
	{
	public:
        Trigger(PlayerbotAI* ai, std::string name = "trigger", int checkInterval = 1) : AiNamedObject(ai, name) {
            this->triggered = false;
			this->checkInterval = checkInterval;
            this->lastCheckTime = time(0) - rand() % checkInterval;
		}
        virtual ~Trigger() {}

	public:
        virtual Event Check();
        virtual void ExternalEvent(std::string param, Player* owner = NULL) {}
        virtual void ExternalEvent(WorldPacket &packet, Player* owner = NULL) {}
        virtual void ExternalEventForce(std::string param, Player* owner = NULL)
        {
            this->param = param;
            SetOwner(owner);
            this->triggered = true;
        }
        virtual bool IsActive() { return false; }
        virtual bool IsAlreadyTriggered() { return triggered; }
        // True only when Check() does nothing and returns no event until an event has set the trigger
        // (AiPlayerbot.ActionPickSkipTriggers leaves such a trigger out of the pass).
        virtual bool FiresOnlyOnEvent() const { return false; }
        virtual NextAction** getHandlers() { return NULL; }
        void Update() {}  //Nonfunctional see AiObjectContext::Update() to enable.
        virtual void Reset() { triggered = false; }
        virtual Unit* GetTarget();
        virtual Value<Unit*>* GetTargetValue();
        virtual std::string GetTargetName() { return "self target"; }

		// rebuffBypass is the caller's answer to BypassIntervalForRebuff() for this pass over one
		// bot's triggers: -1 while nobody has asked yet, then 0 or 1. The answer depends only on
		// the bot (in combat or not, its "force rebuff begin ms" value), not on the trigger, and
		// asking costs a by-name value lookup, so one pass asks at most once.
		bool needCheck(int& rebuffBypass) {
		    // A trigger checked every tick needs neither the bypass nor the clock.
		    if (checkInterval < 2) return true;
		    // During an out-of-combat force-rebuff pass, buff triggers
		    // bypass the check interval and evaluate every tick (donor
		    // Trigger::needCheck) via the IsBuffTrigger hook below.
		    if (IsBuffTrigger() && !IsDebuffTrigger())
		    {
		        if (rebuffBypass < 0)
		            rebuffBypass = BypassIntervalForRebuff() ? 1 : 0;
		        if (rebuffBypass)
		            return true;
		    }

		    time_t now = time(0);
			if (!lastCheckTime || now - lastCheckTime >= checkInterval) {
			    lastCheckTime = now;
				return true;
			}
			return false;
		}

		// Donor parity: buff triggers opt into the force-rebuff per-tick
		// bypass. Base says no; BuffTrigger overrides below. Non-virtual
		// state read stays in the .cpp to keep this header dependency-free.
		virtual bool IsDebuffTrigger() const { return false; }
		virtual bool IsBuffTrigger() const { return false; }
		bool BypassIntervalForRebuff();

#ifdef GenerateBotHelp
        virtual std::string GetHelpName() { return "dummy"; } //Must equal iternal name
        virtual std::string GetHelpDescription() { return "This is a trigger."; }
        virtual std::vector<std::string> GetUsedTriggers() { return {}; }
        virtual std::vector<std::string> GetUsedValues() { return {}; }
#endif

    protected:
		int checkInterval;
		time_t lastCheckTime;
        std::string param;
        bool triggered;
        // The sender by guid, not a raw pointer: a trigger can stay triggered past the tick its event came in.
        ObjectGuid ownerGuid;
        void SetOwner(Player* owner) { ownerGuid = owner ? owner->GetObjectGuid() : ObjectGuid(); }
        // The live sender; false when there was one and it is gone (the trigger is then reset and counted).
        bool LiveOwner(Player*& owner);
	};


    class TriggerNode
    {
    public:
        TriggerNode(std::string name, NextAction** handlers = NULL)
        {
            this->name = name;
            this->handlers = handlers;
            this->trigger = NULL;
        }
        TriggerNode(std::string name, std::initializer_list<NextAction> handlers);
        virtual ~TriggerNode();

    public:
        Trigger* getTrigger() { return trigger; }
        Trigger* GetTrigger() { return getTrigger(); }
        void setTrigger(Trigger* trigger)
        {
            this->trigger = trigger;
            firesOnlyOnEvent = trigger && trigger->FiresOnlyOnEvent();
        }
        bool FiresOnlyOnEvent() const { return firesOnlyOnEvent; }
        std::string getName() { return name; }
        std::string GetName() { return getName(); }

    public:
        NextAction** getHandlers();
        NextAction** GetHandlers() { return getHandlers(); }
        // The node's own list, not a copy: null or ends with a null, and stays the node's. getHandlers() adds the
        // trigger's list (Trigger::getHandlers) behind it.
        NextAction* const* OwnHandlers() const { return handlers; }
        float getFirstRelevance();
        float GetFirstRelevance() { return getFirstRelevance(); }
    private:
        std::string name;
        Trigger* trigger;
        NextAction** handlers;
        bool firesOnlyOnEvent = false; // the trigger's answer, asked once
    };
}

using ai::Trigger;
using ai::TriggerNode;
