#pragma once
#include "ActionBasket.h"

#include <cstddef>
#include <functional>
#include <list>
#include <string>
#include <vector>

namespace ai
{
// One action still queued when a tick ended, as the `.bot why` trace names it.
struct PendingAction
{
    std::string name;
    float relevance = 0.0f;
};

class Queue
{
public:
    Queue(void) {}
public:
    ~Queue(void) {}
public:
    // False when the action was queued already; the basket is then merged into that one and deleted.
	bool Push(ActionBasket *action);
    // The same for an action that is already queued, without a node or a basket of its own. False: it is not queued.
    bool AskAgain(std::string const& name, float relevance, bool skipPrerequisites, Event const& event);
    // AiPlayerbot.ActionPickCompare: a copy of the queue, to fill the old way. It owns its nodes: Clear() it.
    void CopyTo(Queue& other) const;
    void Clear();
    void Swap(Queue& other) { actions.swap(other.actions); }
    // Same actions in the same order, with the same relevance, event, skip mark and age; else what differs first.
    bool SameAs(Queue const& other, std::string& what) const;
	ActionNode* Pop(ActionBasket* action = nullptr);
    ActionBasket* Peek();
	int Size();
	void RemoveExpired();
    // The highest-relevance baskets left in the queue, at most `limit`, for the
    // why trace: these were triggered but a more relevant action ran first.
    void Snapshot(std::vector<PendingAction>& out, size_t limit);
    // Each queued action's name, in queue order (read only; the H-mover diag).
    void ForEachName(std::function<void(std::string const&)> const& f) const;
private:
	std::list<ActionBasket*> actions;
};
}
