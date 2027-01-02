
#include "playerbot/playerbot.h"
#include "NewPlayerNearbyValue.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/policy/rpg/CheapLookupsPolicy.h"
#include "playerbot/strategy/actions/ChooseRpgTargetAction.h"
#include "runtime/BotManager.h"

using namespace ai;

// Added to the sight distance, because the list measures to the edge of the players and a player walks on.
constexpr float kGreetMarginYd = 10.0f;

ObjectGuid NewPlayerNearbyValue::Calculate()
{
    int const mode = RpgRelevanceCacheMode();
    if (mode == 0)
        return FirstUnseen();

    // Most bots have no real player near, and that is a look at a handful of players. The list searches the whole crowd.
    cheaplookups::Stats& stats = cheaplookups::TheStats();
    stats.greetAsked.fetch_add(1, std::memory_order_relaxed);
    if (!ai->HasPlayerNearby(sPlayerbotAIConfig.sightDistance + kGreetMarginYd))
    {
        if (mode == 2)
        {
            Player* const missed = sObjectMgr.GetPlayer(FirstUnseen());
            if (missed && (!missed->IsGameMaster() || missed->IsGMVisible())) // an invisible game master is left out on purpose
                stats.greetMissed.fetch_add(1, std::memory_order_relaxed);
        }
        return ObjectGuid();
    }

    stats.greetNear.fetch_add(1, std::memory_order_relaxed);
    return FirstUnseen();
}

ObjectGuid NewPlayerNearbyValue::FirstUnseen()
{
    std::list<ObjectGuid> players = ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid> >("nearest friendly players")->Get();
    std::set<ObjectGuid>& alreadySeenPlayers = ai->GetAiObjectContext()->GetValue<std::set<ObjectGuid>& >("already seen players")->Get();
    for (std::list<ObjectGuid>::iterator i = players.begin(); i != players.end(); ++i)
    {
        ObjectGuid guid = *i;

        // "New player" means a real player. Greeting is the only consumer of
        // this value, and a pool of hundreds of bots sharing a starting zone
        // would otherwise greet each other on every encounter - text emotes no
        // human reads, and the greet action marks every nearby bot as seen in
        // one pass, so the trigger fires constantly while the pool churns.
        if (TortoiseBots::BotManager::Instance().IsBot(guid))
            continue;

        if (alreadySeenPlayers.find(guid) == alreadySeenPlayers.end())
            return guid;
    }

    return ObjectGuid();
}
