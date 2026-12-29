
#include "playerbot/playerbot.h"
#include "ChooseRpgTargetAction.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/strategy/values/PossibleRpgTargetsValue.h"
#include "playerbot/TravelMgr.h"
#include "runtime/TravelHostileTown.h"
#include "playerbot/strategy/values/BudgetValues.h"
#include "GuildCreateActions.h"
#include "RpgSubActions.h"
#include "playerbot/strategy/values/ItemUsageValue.h"
#include "playerbot/strategy/values/PositionValue.h"
#include "playerbot/strategy/values/TravelValues.h"
#include "playerbot/strategy/values/FreeMoveValues.h"
#include "../../../runtime/HireLifecycle.h"
#include "../../../runtime/policy/hire/HireQuestPolicy.h"
#include "playerbot/TurnProfile.h"
#include "playerbot/policy/travel/TurnDeadlinePolicy.h"
#include "playerbot/policy/rpg/CheapLookupsPolicy.h"
#include "playerbot/HoldObject.h"
#include <iomanip>
#include <atomic>
#include <cstdlib>

using namespace ai;

bool ChooseRpgTargetAction::HasSameTarget(ObjectGuid guid, uint32 max, std::list<ObjectGuid>& nearGuids)
{
    if (ai->HasRealPlayerMaster())
        return false;

    uint32 num = 0;

    for (auto& i : nearGuids)
    {
        Player* player = sObjectMgr.GetPlayer(i);

        if (!player)
            continue;

        if (!ai->IsSafe(player))
            continue;

        PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(player);

        if (!ai)
            continue;

        if (!ai->AllowActivity(GRIND_ACTIVITY))
            continue;

        if (PAI_VALUE(GuidPosition,"rpg target") != guid)
            continue;

        num++;

        if (num >= max)
            return true;
    }

    return false;
}

// AiPlayerbot.RpgRelevanceCache: 0 = getMaxRelevance rebuilds the rpg trigger list for every
// candidate target (old), 1 = the list is built once per GetTargets call and only IsActive runs
// per target, 2 = as 1, and one target in 20 also runs the old path and logs RPGCACHE lines
// when relevance or reason differ. Read here, not in PlayerbotAIConfig.
static int RpgRelevanceCacheMode()
{
    static int const mode = []()
    {
        std::string value;
        for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries("RpgRelevanceCache"))
            if (entry.first == "AiPlayerbot.RpgRelevanceCache")
                value = entry.second;
        if (value.empty())
            value = sConfig.GetStringDefault("AiPlayerbot.RpgRelevanceCache", "0");
        int const read = value.empty() ? 0 : std::atoi(value.c_str());
        return read < 0 ? 0 : read > 2 ? 2 : read;
    }();
    return mode;
}
// AiPlayerbot.RpgTargetYield: 1 = GetTargets stops scoring once the turn is past BotTurnDeadlineMs and a target has a score.
static bool RpgTargetYieldOn()
{
    static bool const on = []()
    {
        std::string value;
        for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries("RpgTargetYield"))
            if (entry.first == "AiPlayerbot.RpgTargetYield")
                value = entry.second;
        if (value.empty())
            value = sConfig.GetStringDefault("AiPlayerbot.RpgTargetYield", "0");
        return std::atoi(value.c_str()) != 0;
    }();
    return on;
}
constexpr uint32 kRpgCacheShadowEvery = 20;   // mode 2: one target in 20 also runs the old path
constexpr uint32 kRpgCacheSummaryEvery = 50;  // mode 2: an RPGCACHE summary line every 50 samples

#define SkipRpgTarget(reason){ if(debug) debugTargets[guidP] = reason; continue;}

std::unordered_map<ObjectGuid, float> ChooseRpgTargetAction::GetTargets(Player* requester, bool debug)
{
    TravelTarget* travelTarget = AI_VALUE(TravelTarget*, "travel target");
    focusQuestTravelList focusList = AI_VALUE(focusQuestTravelList, "focus travel target");

    GuidPosition masterRpgTarget;
    if (requester && ai->IsSafe(requester) && PlayerbotAIStorage::Instance().GetAI(requester))
    {
        Player* player = requester;
        masterRpgTarget = PAI_VALUE(GuidPosition, "rpg target");
    }

    std::unordered_map<ObjectGuid, float> targets;
    std::vector<ObjectGuid> targetList;

    //Gather all nearby npc's (+some creatures), game objects and players.
    std::list<ObjectGuid> possibleTargets = AI_VALUE(std::list<ObjectGuid>, "possible rpg targets");
    std::list<ObjectGuid> possibleObjects = bot->GetMap()->IsDungeon() ? AI_VALUE(std::list<ObjectGuid>, "nearest game objects") : AI_VALUE(std::list<ObjectGuid>, "nearest game objects no los");
    std::list<ObjectGuid> possiblePlayers = AI_VALUE(std::list<ObjectGuid>, "nearest friendly players");

    //List of targets that we rpg'ed with before and should be ignored.
    std::set<ObjectGuid>& ignoreList = AI_VALUE(std::set<ObjectGuid>&, "ignore rpg target");

    //Add all targets with an initial priority of 0.
    for (auto target : possibleTargets)
        targets[target] = -1.0f;

    for (auto target : possibleObjects)
        targets[target] = -1.0f;

    //Add up to 5 random players.
    for (uint32 i = 0; i < 5 && possiblePlayers.size(); i++)
    {
        auto p = possiblePlayers.begin();
        std::advance(p, urand(0, possiblePlayers.size() - 1));
        if (ignoreList.find(*p) != ignoreList.end())
            continue;

        targets[*p] = -1.0f;
        possiblePlayers.erase(p);
    }

    if (targets.empty())
        return targets;

    uint32 ignored = 0;

    //1 in 10 chance to skip the ignore list. Otherwise remove targets that should be ignored.
    if (urand(0, 9))
    {
        for (auto target : ignoreList)
        {
            targets.erase(target);
            ignored++;
        }
    }

    if (debug || ai->HasStrategy("debug rpg", BotState::BOT_STATE_NON_COMBAT))
    {
        std::ostringstream out;
        out << "Rpg: found ";
        out << std::to_string(possibleTargets.size()) + " targets,";
        out << std::to_string(possibleObjects.size()) + " objects,";
        out << std::to_string(possiblePlayers.size()) + " players.";
        out << " Of which " + std::to_string(ignored) + " are ignored.";
        ai->TellPlayerNoFacing(requester, out);
    }

    //Force RpgTrigger to be active even if we aren't currently close to the rpg target.
    SET_AI_VALUE(std::string, "next rpg action", this->GetName());

    bool hasGoodRelevance = false;
    rgpActionReason.clear();

    //Shuffle the target list to randomly process it each time.
    for (auto& target : targets)
        targetList.push_back(target.first);

    std::shuffle(targetList.begin(), targetList.end(), *GetRandomGenerator());

    //Only check up to 50 targets. Selfbots and bots with a real master can check more.
    uint16 checked = 0, sametarget = 0, maxCheck = 50;
    if (ai->HasRealPlayerMaster())
        maxCheck = 500;

    std::unordered_map<ObjectGuid, std::string> debugTargets;

    // AiPlayerbot.RpgRelevanceCache: the rpg trigger list, built on the first target that needs it.
    int const relevanceCacheMode = RpgRelevanceCacheMode();
    std::vector<RpgRelevanceNode> relevanceNodes;
    bool relevanceNodesBuilt = false;

    cheaplookups::CraftPick craftPick(ai); // what the bot can craft: worked out once for all targets below

    bool const yields = RpgTargetYieldOn();
    uint32 scored = 0;    // targets Execute can choose from
    bool stopped = false; // only the travel target is still scored

    for (auto& guid : targetList)
    {
        GuidPosition guidP(guid, bot->GetMapId(), bot->GetInstanceId());

        if (!stopped && ai::turndeadline::StopScoring(yields, scored))
        {
            stopped = true;
            ai::turndeadline::TheStats().rpgStops.fetch_add(1, std::memory_order_relaxed);
        }
        if (stopped && (!travelTarget->GetEntry() || (uint32)std::abs(travelTarget->GetEntry()) != guidP.GetEntry()))
            continue;

        if (!guidP)
            SkipRpgTarget("not found on map/instance.");

        // Area level gate: do not select RPG targets in areas significantly higher level than the bot
        int32 targetAreaLevel = guidP.GetAreaLevel();
        if (targetAreaLevel > 0 && targetAreaLevel > (int32)bot->GetLevel() + 5)
            SkipRpgTarget("Area level too high.");

        // Never approach Mysterious Stranger NPCs — they offer challenge quests bots must not take.
        if (guidP.IsCreature())
        {
            static const uint32 ignoredRpgNpcEntries[] = { 81030, 62609 }; // Mysterious Stranger variants
            bool isIgnoredNpc = false;
            for (uint32 entry : ignoredRpgNpcEntries)
                if ((uint32)guidP.GetEntry() == entry)
                    isIgnoredNpc = true;
            // Hired companions never approach a <Mercenary Hire> recruiter on
            // their own either: they follow their master. Owned alts and pool
            // bots are untouched.
            if (!isIgnoredNpc && TortoiseBots::HireLifecycle::Instance().IsHired(bot->GetObjectGuid()) &&
                TortoiseBots::IsHireQuestRecruiterEntry((uint32)guidP.GetEntry()))
                isIgnoredNpc = true;
            if (isIgnoredNpc)
                SkipRpgTarget("NPC is a challenge-quest giver that bots must ignore.");
        }

        bool isTravelTarget = (travelTarget->GetEntry() != 0 &&
                               (uint32)std::abs(travelTarget->GetEntry()) == guidP.GetEntry());

        //Stop to save peformance.
        if (checked >= maxCheck && !isTravelTarget)
            continue;

        //Check if we are allowed to move to this position. This is based on movement strategies follow, free, guard, stay. Bots are limited to finding targets near the center of those movement strategies.
        //For bots with real players they are also slightly limited in range unless the player stands still for a while. See free move values.
        if (guidP.GetWorldObject(bot->GetInstanceId()) && !CanFreeMoveValue::CanFreeMoveTo(ai, guidP))
            SkipRpgTarget("Can not free move to.");

        if (guidP.IsGameObject())
        {
            //Ignore game objects that are not spawned or being used by others.
            GameObject* go = guidP.GetGameObject(bot->GetInstanceId());
            if (!go || !sServerFacade.isSpawned(go)
                || go->getLootState() != GO_READY
                || go->GetGoState() != GO_STATE_READY)
                SkipRpgTarget("Go is not spawned, ready or is in use.");

            //Ignore objects that are too high or low compared to the bot.
            if (fabs(go->getPositionZ() - bot->getPositionZ()) > 20.f)
                SkipRpgTarget("Go is too high/low compared to bot.");

            // Never pick an environmental-damage trap (e.g. a "Campfire" GO that also deals
            // fire damage) as an RPG destination - reactive avoidance alone can't fully
            // protect a bot when its actual goal is to walk up to and "use" this exact object
            // (RpgUseTrigger treats GAMEOBJECT_TYPE_TRAP as usable, RpgTriggers.cpp:578),
            // which sends it straight into the real damage radius on arrival regardless of
            // how tight the reactive flee radius is.
            if (sServerFacade.IsEnvironmentalDamageTrap(go))
                SkipRpgTarget("Go is an environmental-damage trap, not a real RPG destination.");

            if (HoldObject::Skips(bot, go->GetGOInfo(), HoldObject::From::Choose))
                SkipRpgTarget("Go holds its user for a long time.");
        }
        else if (guidP.IsPlayer())
        {
            Player* player = guidP.GetPlayer();

            //Ignore players that can not be found.
            if (!player)
                SkipRpgTarget("Can not find player.");

            //Ignore yourself.
            if (player == bot)
                SkipRpgTarget("Player is bot.");

            if (!ai->IsSafe(player))
                SkipRpgTarget("Player is not safe.");

            if (PlayerbotAIStorage::Instance().GetAI(player))
            {
                GuidPosition guidPP = PAI_VALUE(GuidPosition, "rpg target");

                //Ignore bots that are rpg'ing with another player. This is to prevent two bots rpg-ing with eachother.
                if (guidPP.IsPlayer())
                    SkipRpgTarget("Player has bot as rpg target.");

                //Leaders are not allowed to rpg with groupmembers to prevent follow from making members run away.
                if (bot->GetGroup() && player->GetGroup() == bot->GetGroup() && bot->GetGroup()->IsLeader(bot->getObjectGuid()))
                    SkipRpgTarget("Player is group member and I am leader of same group.");
            }
        }

        //Limit the amount of bots that can rpg with 1 target. Only if the calculation doesn't involve checking 200+ players.
        if (possiblePlayers.size() < 200 && HasSameTarget(guidP, urand(5, 15), possiblePlayers))
        {
            sametarget++;
            SkipRpgTarget("Too many bots are rpging with this npc.");
        }

        //For all rpg actions that are triggered/possible for this target get the highest relevance.
        float relevance;
        if (relevanceCacheMode == 0)
            relevance = getMaxRelevance(guidP);
        else
        {
            if (!relevanceNodesBuilt)
            {
                static uint16_t profBuildSlot = 0;
                ai::turnprof::SectionScope profBuild(profBuildSlot, "rpg relevance build");
                relevanceNodes = BuildRpgRelevanceNodes();
                relevanceNodesBuilt = true;
            }
            {
                static uint16_t profEvalSlot = 0;
                ai::turnprof::SectionScope profEval(profEvalSlot, "rpg relevance eval");
                relevance = getMaxRelevanceCached(guidP, relevanceNodes);
            }

            // Mode 2: one target in 20 also runs the old path, twice. Some rpg triggers roll
            // a random number, so the old path can disagree with itself: oldSelfDiffer counts
            // that, and differ (cached vs old) should match it. The bot keeps the cached
            // result either way, so mode 2 picks exactly like mode 1.
            static std::atomic<uint32> rpgChecks{ 0 }, rpgSampled{ 0 }, rpgDiffer{ 0 }, rpgOldSelfDiffer{ 0 };
            if (relevanceCacheMode == 2 &&
                (rpgChecks.fetch_add(1, std::memory_order_relaxed) + 1) % kRpgCacheShadowEvery == 0)
            {
                uint32 const sample = rpgSampled.fetch_add(1, std::memory_order_relaxed) + 1;
                auto const cachedIt = rgpActionReason.find(guidP);
                bool const cachedHas = cachedIt != rgpActionReason.end();
                std::string const cachedReason = cachedHas ? cachedIt->second : std::string();

                // One old-path run from the same start the cached run had: no reason entry yet.
                auto runOld = [&](float& oldRelevance, std::string& oldReason)
                {
                    rgpActionReason.erase(guidP);
                    oldRelevance = getMaxRelevance(guidP);
                    auto const oldIt = rgpActionReason.find(guidP);
                    oldReason = oldIt != rgpActionReason.end() ? oldIt->second : std::string();
                };
                float oldRelevance = 0.0f, oldRelevance2 = 0.0f;
                std::string oldReason, oldReason2;
                runOld(oldRelevance, oldReason);
                runOld(oldRelevance2, oldReason2);

                if (cachedHas)
                    rgpActionReason[guidP] = cachedReason;
                else
                    rgpActionReason.erase(guidP);

                if (oldRelevance2 != oldRelevance || oldReason2 != oldReason)
                    rpgOldSelfDiffer.fetch_add(1, std::memory_order_relaxed);

                if (oldRelevance != relevance || oldReason != cachedReason)
                {
                    rpgDiffer.fetch_add(1, std::memory_order_relaxed);
                    sLog.outBasic("RPGCACHE differ bot=%s entry=%u cached=%.0f '%s' old=%.0f '%s' oldAgain=%.0f '%s'",
                        bot->GetName(), guidP.GetEntry(), relevance, cachedReason.c_str(), oldRelevance, oldReason.c_str(),
                        oldRelevance2, oldReason2.c_str());
                }
                if (sample % kRpgCacheSummaryEvery == 0)
                    sLog.outBasic("RPGCACHE summary checks=%u sampled=%u differ=%u oldSelfDiffer=%u",
                        rpgChecks.load(std::memory_order_relaxed), sample, rpgDiffer.load(std::memory_order_relaxed),
                        rpgOldSelfDiffer.load(std::memory_order_relaxed));
            }
        }

        //If this rpg target is our travel target increase the relevance by 50% to make it more likely to be picked.
        if (isTravelTarget)
        {
            if (focusList.empty())
                relevance *= 1.5f;
            else
                relevance *= 10.0f;
        }

        //If we already had a different target with a relevance above 1 and this only has 1 (trivial) skip this target.
        if (!hasGoodRelevance || relevance > 1.0f)
        {
            float newRelevance = relevance;

            //Scale relevance based on distance
            hasGoodRelevance = true;

            if (!isTravelTarget || focusList.empty())
            {
                newRelevance = newRelevance / (1 + sqrt(guidP.sqDistance(bot)) / 30);

                if (relevance > 1.0f && newRelevance <= 1.0f)
                    newRelevance = 1.01f;
            }

            targets[guidP] = newRelevance;
            if (newRelevance > 0.0f)
                ++scored;
        }

        checked++;
    }

    if (debug)
    {
        std::sort(targetList.begin(), targetList.end(), [targets](ObjectGuid i, ObjectGuid j) {return targets.at(i) < targets.at(j); });

        for (auto& target : targetList)
        {
            GuidPosition guidP(target, bot->GetMapId(), bot->GetInstanceId());
            std::ostringstream out;
            out << chat->formatGuidPosition(guidP, bot) << " " << targets.at(target) << " ";

            if (debugTargets[target].empty())
                out << rgpActionReason[target];
            else
                out << debugTargets[target];

            ai->TellPlayerNoFacing(requester, out);
        }
    }

    return targets;
}

// AiPlayerbot.RpgRelevanceCache: the part of getMaxRelevance that does not depend on the target.
// Same strategy order, same trigger order, same lookups; a node with a first relevance above 2
// is never read there, so it is left out. Trigger handlers come from the strategy and from
// Trigger::getHandlers, which no trigger overrides, so they are the same for every target.
std::vector<ChooseRpgTargetAction::RpgRelevanceNode> ChooseRpgTargetAction::BuildRpgRelevanceNodes()
{
    std::vector<RpgRelevanceNode> nodes;
    std::list<TriggerNode*> triggerNodes;

    std::set<std::string> strategies;
    ai->GetAiObjectContext()->GetSupportedStrategies(strategies);
    for (auto& strategy : strategies)
    {
        if (strategy.find("rpg") == std::string::npos)
            continue;

        if (!ai->HasStrategy(strategy, BotState::BOT_STATE_NON_COMBAT))
            continue;

        Strategy* rpgStrategy = ai->GetAiObjectContext()->GetStrategy(strategy);

        rpgStrategy->InitTriggers(triggerNodes, BotState::BOT_STATE_NON_COMBAT);

        for (auto& triggerNode : triggerNodes)
        {
            Trigger* trigger = context->GetTrigger(triggerNode->GetName());

            if (!trigger)
                continue;

            triggerNode->setTrigger(trigger);

            float const relevance = triggerNode->GetFirstRelevance();
            if (relevance > 2.0f)
                continue;

            RpgRelevanceNode node{ trigger, relevance, false, nullptr, triggerNode->GetName() };
            // Resolve only while the profile runs (it is the profiling thread's table).
            if (ai::turnprof::Active())
                node.profSlot = ai::turnprof::Resolve(ai::turnprof::KIND_SECTION, "rpg eval " + node.triggerName);

            NextAction** nextActions = triggerNode->GetHandlers();
            for (int32 i = 0; i < NextAction::size(nextActions); i++)
            {
                Action* action = ai->GetAiObjectContext()->GetAction(nextActions[i]->GetName());

                if (dynamic_cast<RpgEnabled*>(action))
                    node.isRpg = true;

                if (RpgSubAction* subAction = dynamic_cast<RpgSubAction*>(action))
                    node.lastSubAction = subAction;
            }
            NextAction::destroy(nextActions);

            nodes.push_back(std::move(node));
        }

        for (TriggerNode* triggerNode : triggerNodes)
            delete triggerNode;

        triggerNodes.clear();
    }

    return nodes;
}

// getMaxRelevance on a prebuilt node list: the same reads, in the same order, with the same result.
float ChooseRpgTargetAction::getMaxRelevanceCached(GuidPosition guidP, std::vector<RpgRelevanceNode> const& nodes)
{
    GuidPosition currentRpgTarget = AI_VALUE(GuidPosition, "rpg target");
    SET_AI_VALUE(GuidPosition, "rpg target", guidP);

    float maxRelevance = 0.0f;

    // Times one node's work for this target under its "rpg eval <trigger>" line (BOTPROF only).
    struct NodeProfile
    {
        bool entered;
        explicit NodeProfile(uint16_t slot) : entered(slot && ai::turnprof::Active() && ai::turnprof::Enter(slot)) {}
        ~NodeProfile() { if (entered) ai::turnprof::Leave(); }
    };

    for (RpgRelevanceNode const& node : nodes)
    {
        if (node.relevance < maxRelevance)
            continue;

        NodeProfile const profile(node.profSlot);

        if (!node.trigger->IsActive())
            continue;

        // Asked here, with the candidate as rpg target, as the old path did.
        if (node.lastSubAction)
            rgpActionReason[guidP] = node.lastSubAction->GetRpgActionName();

        if (node.isRpg)
        {
            maxRelevance = node.relevance;
            if (rgpActionReason[guidP].empty())
                rgpActionReason[guidP] = node.triggerName;
        }
    }

    SET_AI_VALUE(GuidPosition, "rpg target", currentRpgTarget);

    if (!maxRelevance)
        return 0.0;

    return floor((maxRelevance - 1.0) * 1000.0f);
}

//This method will temporary set the rpg target and finds the highest rpg action relevance that 'could' be triggered when near the target.
float ChooseRpgTargetAction::getMaxRelevance(GuidPosition guidP)
{
    GuidPosition currentRpgTarget = AI_VALUE(GuidPosition, "rpg target");
    SET_AI_VALUE(GuidPosition, "rpg target", guidP);

    Strategy* rpgStrategy;

    std::list<TriggerNode*> triggerNodes;

    float maxRelevance = 0.0f;

    //Loop over all strategies containing rpg that are enabled.
    std::set<std::string> strategies;
    ai->GetAiObjectContext()->GetSupportedStrategies(strategies);
    for (auto& strategy : strategies)
    {
        if (strategy.find("rpg") == std::string::npos)
            continue;

        if (!ai->HasStrategy(strategy, BotState::BOT_STATE_NON_COMBAT))
            continue;

        rpgStrategy = ai->GetAiObjectContext()->GetStrategy(strategy);

        rpgStrategy->InitTriggers(triggerNodes, BotState::BOT_STATE_NON_COMBAT);

        //Loop over all triggers of this strategy.
        for (auto& triggerNode : triggerNodes)
        {
            Trigger* trigger = context->GetTrigger(triggerNode->GetName());

            if (trigger)
            {
                triggerNode->setTrigger(trigger);

                if (triggerNode->GetFirstRelevance() < maxRelevance || triggerNode->GetFirstRelevance() > 2.0f)
                    continue;

                Trigger* trigger = triggerNode->GetTrigger();

                if (!trigger->IsActive())
                    continue;

                NextAction** nextActions = triggerNode->GetHandlers();

                bool isRpg = false;

                //Loop over all actions triggered by this trigger and check if any is an 'rpg action'.
                for (int32 i = 0; i < NextAction::size(nextActions); i++)
                {
                    NextAction* nextAction = nextActions[i];

                    Action* action = ai->GetAiObjectContext()->GetAction(nextAction->GetName());

                    if (dynamic_cast<RpgEnabled*>(action))
                        isRpg = true;

                    RpgSubAction* subAction = dynamic_cast<RpgSubAction*>(action);

                    if (subAction)
                        rgpActionReason[guidP] = subAction->GetRpgActionName();
                }
                NextAction::destroy(nextActions);

                //Note the highest relevance of this node and the reason it triggers.
                if (isRpg)
                {
                    maxRelevance = triggerNode->GetFirstRelevance();
                    if (rgpActionReason[guidP].empty())
                        rgpActionReason[guidP] = triggerNode->GetName();
                }
            }
        }

        for (std::list<TriggerNode*>::iterator i = triggerNodes.begin(); i != triggerNodes.end(); i++)
        {
            TriggerNode* trigger = *i;
            delete trigger;
        }

        triggerNodes.clear();
    }

    SET_AI_VALUE(GuidPosition,"rpg target", currentRpgTarget);

    if (!maxRelevance)
        return 0.0;

    //Normalize the relevances from normal engine level to rpg level for better comparison with distance.
    //Ie. trivial actions have 1.001f => 1, normal actions have 1.050f => 50.
    return floor((maxRelevance - 1.0) * 1000.0f);
}

bool ChooseRpgTargetAction::Execute(Event& event)
{
    Player* requester = event.GetOwner() ? event.GetOwner() : GetMaster();
    std::unordered_map<ObjectGuid, float> targets = GetTargets(requester);

    if (targets.empty())
        return false;

    GuidPosition masterRpgTarget;
    if (requester && ai->IsSafe(requester) && PlayerbotAIStorage::Instance().GetAI(requester))
    {
        Player* player = requester;
        masterRpgTarget = PAI_VALUE(GuidPosition, "rpg target");
    }

    //Enable range check for rpg triggers.
    SET_AI_VALUE(std::string, "next rpg action", "");

    bool hasGoodRelevance = false;
    for (auto& [target, relevance] : targets)
    {
        if (relevance > 1.0f)
        {
            hasGoodRelevance = true;
            break;
        }
    }

    uint32 checked = 0;
    // H-2 (AiPlayerbot.TravelAvoidHostileTown): a masterless bot leaves rpg targets in a guarded town hostile to it
    // (the relocate's test; neutral towns only at 2).
    bool const h2Town = TortoiseBots::TravelHostileTown::On() && sPlayerbotAIConfig.avoidHostileTowns &&
        !ai->HasRealPlayerMaster();
    for (auto it = begin(targets); it != end(targets);)
    {
        if (it->second >= 0)
            checked++;

        bool shouldErase = false;
        if (it->second <= 0) //Remove empty targets.
            shouldErase = true;
        else if (h2Town && GuidPosition(it->first, bot->GetMapId(), bot->GetInstanceId()).IsGuardedHostileTownFor(bot, 60.0f,
            TortoiseBots::TravelHostileTown::NeutralToo()))
        {
            TortoiseBots::TravelHostileTown::TheCounts().rpg.fetch_add(1, std::memory_order_relaxed);
            shouldErase = true;
        }
        else if (hasGoodRelevance && it->second <= 1.0)  //Remove useless targets if there's any good ones.
            shouldErase = true;
        else if (!hasGoodRelevance && requester && requester != bot && (!masterRpgTarget || it->first != masterRpgTarget)) //Remove useless targets if it's not masters target. This prevents group members running all over the place to emote with random npc's which aren't near the master.
            shouldErase = true;

        if (shouldErase)
            it = targets.erase(it);
        else
            ++it;
    }

    //We have no targets. Quit.
    if (targets.empty())
    {
        if (ai->HasStrategy("debug rpg", BotState::BOT_STATE_NON_COMBAT))
        {
            std::ostringstream out;
            out << "found: no targets, " << checked << " checked.";
            ai->TellPlayerNoFacing(requester, out);
        }
        RESET_AI_VALUE(std::set<ObjectGuid>&,"ignore rpg target");
        RESET_AI_VALUE(GuidPosition, "rpg target");
        return false;
    }

    //Report the list of potential targets and their relevance and reason for interaction.
    if (ai->HasStrategy("debug rpg", BotState::BOT_STATE_NON_COMBAT))
    {
        std::vector<std::pair<ObjectGuid, float>> sortedTargets(targets.begin(), targets.end());

        std::sort(sortedTargets.begin(), sortedTargets.end(), [](std::pair<ObjectGuid, float>i, std::pair<ObjectGuid, float> j) {return i.second > j.second; });

        ai->TellPlayerNoFacing(requester, "------" + std::to_string(targets.size()) + "------");

        uint32 checked = 0;

        for (auto target : sortedTargets)
        {
            GuidPosition guidP(target.first, bot->GetMapId(), bot->GetInstanceId());

            if (!guidP.GetWorldObject(bot->GetInstanceId()))
                continue;

            std::ostringstream out;
            out << chat->formatWorldobject(guidP.GetWorldObject(bot->GetInstanceId()));

            out << std::fixed << std::setprecision(2);
            out << " " << rgpActionReason[guidP] << " " << target.second;

            ai->TellPlayerNoFacing(requester, out);

            checked++;

            if (checked >= 10)
            {
                std::ostringstream out;
                out << "and " << (sortedTargets.size()-checked) << " more...";
                ai->TellPlayerNoFacing(requester, out);
                break;
            }
        }
    }

    std::set<ObjectGuid>& ignoreList = AI_VALUE(std::set<ObjectGuid>&, "ignore rpg target");

    std::vector<ObjectGuid> guidps;
    std::vector<float> relevances;

    //If we have only trivial targets ignore them all the next time we look for a new target.
    for (auto& target : targets)
    {
        if (!target.second || target.second < 0)
            continue;

        guidps.push_back(target.first);
        relevances.push_back(target.second);

        if (target.second == 1)
            ignoreList.insert(target.first);
    }

    //If we can't find a target clear ignore list and try again later.
    if (guidps.empty())
    {
        RESET_AI_VALUE(std::set<ObjectGuid>&, "ignore rpg target");
        RESET_AI_VALUE(GuidPosition, "rpg target");
        return false;
    }

    //We pick a random target from the list with targets having a higher relevance of being picked.
    std::mt19937 gen(time(0));
    WeightedShuffle(guidps.begin(), guidps.end(), relevances.begin(), relevances.end(), gen);
    GuidPosition guidP(guidps.front(),bot->GetMapId(), bot->GetInstanceId());

    //If we can't find a target clear ignore list and try again later.
    if (!guidP)
    {
        RESET_AI_VALUE(std::set<ObjectGuid>&, "ignore rpg target");
        RESET_AI_VALUE(GuidPosition, "rpg target");
        return false;
    }

    //Report the target that was found.
    if ((ai->HasStrategy("debug", BotState::BOT_STATE_NON_COMBAT) || ai->HasStrategy("debug rpg", BotState::BOT_STATE_NON_COMBAT)) && guidP.GetWorldObject(bot->GetInstanceId()))
    {
        std::ostringstream out;
        out << "found: ";
        out << chat->formatWorldobject(guidP.GetWorldObject(bot->GetInstanceId()));

        out << std::fixed << std::setprecision(2);
        out << " " << rgpActionReason[guidP] << " " << targets[guidP];

        ai->TellPlayerNoFacing(requester, out);
    }

    //Save the current rpg target and the ignorelist.
    SET_AI_VALUE(GuidPosition, "rpg target", guidP);
    ignoreList.clear();

    return true;
}

// Gate shared with MoveToRpgTargetAction::isUseful. Until 2026-10-07 only a
// travelling target (TRAVEL) held the rpg layer back; #527 widened it to any
// active target so rpg stopped hijacking journeys, but that also covered the
// arrived trip (WORK). An arrived pool bot then never chose the auctioneer,
// mailbox or rpg spot it had walked to (its 50% travel-target bonus above),
// stood until the 30 s work-idle release and re-picked the same NPC - live
// 2026-10-11: 2 "choose rpg target" in 74,972 dashboard samples, and 36 of
// 108 three-minute standstills cycled through WORK this way. The donor
// (mod-playerbots ChooseRpgTargetAction::isUseful) has no travel gate at all;
// this keeps #527's guard for a journey in flight and releases WORK only.
bool ChooseRpgTargetAction::TravelJourneyInFlight(PlayerbotAI* ai)
{
    AiObjectContext* context = ai->GetAiObjectContext();
    TravelTarget* travelTarget = AI_VALUE(TravelTarget*, "travel target");

    if (!travelTarget || !travelTarget->IsActive())
        return false;

    return travelTarget->GetStatus() != TravelStatus::TRAVEL_STATUS_WORK;
}

bool ChooseRpgTargetAction::isUseful()
{
    if (!ai->AllowActivity(RPG_ACTIVITY))
        return false;

    GuidPosition guidP = AI_VALUE(GuidPosition, "rpg target");

    if (guidP && guidP.distance(bot) < sPlayerbotAIConfig.reactDistance * 2)
        return false;

    if (TravelJourneyInFlight(ai))
        return false;

    if (AI_VALUE(std::list<ObjectGuid>, "possible rpg targets").empty())
        return false;

    //Not stay, not guard, not combat, not trading and group ready.
    if (!AI_VALUE(bool, "can move around"))
        return false;

    //Check if nearby rpg targets (max rpg distance) can be inside the free move range at al.
    float range = AI_VALUE(float, "free move range");
    if(range)
    {
        GuidPosition center(AI_VALUE(GuidPosition, "free move center"));

        if (center.GetMapId() != bot->GetMapId())
            return false;

        if (center.sqDistance2d(bot) > range * range + sPlayerbotAIConfig.rpgDistance * sPlayerbotAIConfig.rpgDistance)
            return false;
    }

    return true;
}