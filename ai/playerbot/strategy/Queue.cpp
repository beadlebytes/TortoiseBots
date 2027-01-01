
#include "playerbot/playerbot.h"
#include "Action.h"
#include "Queue.h"

#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/policy/engine/ActionPickPolicy.h"

#include <algorithm>

using namespace ai;


bool Queue::Push(ActionBasket *action)
{
	if (action)
    {
        for (std::list<ActionBasket*>::iterator iter = actions.begin(); iter != actions.end(); iter++)
        {
            ActionBasket* basket = *iter;
            if (action->getAction()->getName() == basket->getAction()->getName())
            {
                if (basket->getRelevance() < action->getRelevance())
                {
                    basket->setRelevance(action->getRelevance());
                    basket->setEvent(action->getEvent());
                }
                // A fresh request (trigger, default, alternative, continuer)
                // re-arms the prerequisites. The skip mark only belongs to the
                // PushAgain after a prerequisite: kept across ticks, every other
                // tick ran the action without its walk-up (out of reach, so
                // impossible) and a lower action such as follow ran instead.
                if (!action->isSkipPrerequisites())
                    basket->clearSkipPrerequisites();
				ActionNode *actionNode = action->getAction();
				if (actionNode)
				    delete actionNode;
                delete action;
                return false;
            }
        }
		actions.push_back(action);
    }
    return true;
}

bool Queue::AskAgain(std::string const& name, float relevance, bool skipPrerequisites, Event const& event)
{
    for (ActionBasket* basket : actions)
    {
        if (basket->getAction()->NameRef() != name)
            continue;
        actionpick::Again const again = actionpick::AskedAgain(basket->getRelevance(), relevance, skipPrerequisites);
        if (again.raise)
        {
            basket->setRelevance(relevance);
            basket->setEvent(event);
        }
        if (again.rearm)
            basket->clearSkipPrerequisites();
        return true;
    }
    return false;
}

void Queue::CopyTo(Queue& other) const
{
    for (ActionBasket* basket : actions)
    {
        ActionBasket* const copy = new ActionBasket(*basket);
        copy->setAction(new ActionNode(*basket->getAction()));
        other.actions.push_back(copy);
    }
}

void Queue::Clear()
{
    for (ActionBasket* basket : actions)
    {
        delete basket->getAction();
        delete basket;
    }
    actions.clear();
}

bool Queue::SameAs(Queue const& other, std::string& what) const
{
    auto mine = actions.begin();
    auto theirs = other.actions.begin();
    for (; mine != actions.end() && theirs != other.actions.end(); ++mine, ++theirs)
    {
        ActionBasket& a = **mine;
        ActionBasket& b = **theirs;
        char const* field = nullptr;
        if (a.getAction()->NameRef() != b.getAction()->NameRef())
            field = "name";
        else if (a.getAction()->getAction() != b.getAction()->getAction())
            field = "action";
        else if (a.getRelevance() != b.getRelevance())
            field = "relevance";
        else if (a.isSkipPrerequisites() != b.isSkipPrerequisites())
            field = "skip";
        else if (!a.EventRef().SameAs(b.EventRef()))
            field = "event";
        // The two are queued one after the other, so the clock may have gone on by a second in between.
        else if (a.Created() > b.Created() + 1 || b.Created() > a.Created() + 1)
            field = "age";
        if (!field)
            continue;
        what = std::string(field) + " new=" + a.getAction()->NameRef() + "/" + std::to_string(a.getRelevance()) +
            " old=" + b.getAction()->NameRef() + "/" + std::to_string(b.getRelevance());
        return false;
    }
    if (actions.size() == other.actions.size())
        return true;
    what = "length new=" + std::to_string(actions.size()) + " old=" + std::to_string(other.actions.size());
    return false;
}

ActionNode* Queue::Pop(ActionBasket* action)
{
    ActionBasket* selection = action;
    if (selection == nullptr)
    {
        float max = -400;
        for (std::list<ActionBasket*>::iterator iter = actions.begin(); iter != actions.end(); iter++)
        {
            ActionBasket* basket = *iter;
            if (basket->getRelevance() > max)
            {
                max = basket->getRelevance();
                selection = basket;
            }
        }
    }

    if (selection != nullptr)
    {
        ActionNode* action = selection->getAction();
        actions.remove(selection);
        delete selection;
        return action;
    }

    return nullptr;
}

ActionBasket* Queue::Peek()
{
    float max = -400;
    ActionBasket* selection = NULL;
    for (std::list<ActionBasket*>::iterator iter = actions.begin(); iter != actions.end(); iter++)
    {
        ActionBasket* basket = *iter;
        if (basket->getRelevance() > max)
        {
            max = basket->getRelevance();
            selection = basket;
        }
    }
    return selection;
}

int Queue::Size()
{
	return actions.size();
}

void Queue::RemoveExpired()
{
    std::list<ActionBasket*> expired;
    for (std::list<ActionBasket*>::iterator iter = actions.begin(); iter != actions.end(); iter++)
    {
        ActionBasket* basket = *iter;
        if (sPlayerbotAIConfig.expireActionTime && basket->isExpired(sPlayerbotAIConfig.expireActionTime / 1000))
            expired.push_back(basket);
    }

    for (std::list<ActionBasket*>::iterator iter = expired.begin(); iter != expired.end(); iter++)
    {
        ActionBasket* basket = *iter;
        actions.remove(basket);
        ActionNode* action = basket->getAction();
        if (action)
        {
            sLog.outDebug("Action %s is expired", action->getName().c_str());
            delete action;
        }
        delete basket;
    }
}

void Queue::ForEachName(std::function<void(std::string const&)> const& f) const
{
    for (ActionBasket* basket : actions)
        if (ActionNode* node = basket ? basket->getAction() : nullptr)
            f(node->getName());
}

void Queue::Snapshot(std::vector<PendingAction>& out, size_t limit)
{
    out.clear();
    for (ActionBasket* basket : actions)
    {
        ActionNode* node = basket ? basket->getAction() : nullptr;
        if (!node)
            continue;
        out.push_back(PendingAction{ node->getName(), basket->getRelevance() });
    }
    std::sort(out.begin(), out.end(),
        [](PendingAction const& a, PendingAction const& b) { return a.relevance > b.relevance; });
    if (out.size() > limit)
        out.resize(limit);
}
