// pi-lens-ignore-file: clang:pp_file_not_found,clang:unknown_typename,clang:use_of_undeclared_identifier,clang:unknown_type_name,clang:undeclared_var_use,clang:incomplete_member_access
#include "OpenGroupService.h"

#include "BotActivityLease.h"
#include "BotManager.h"
#include "BotOverrides.h"
#include "CommandedGroupQuery.h"
#include "DowntimeService.h"
#include "GuildOrderPoolPolicy.h"
#include "GuildOrderStore.h"
#include "HireLifecycle.h"
#include "OpenGroupBots.h"
#include "OpenGroupQuery.h"
#include "PlayerbotAIStorage.h"
#include "RemoteCommanderTasks.h"
#include "RunReleaseHold.h"

#include "../ai/playerbot/playerbot.h"
#include "../ai/playerbot/PlayerbotAI.h"
#include "../ai/playerbot/PlayerbotAIConfig.h"
#include "../ai/playerbot/RandomBotFacade.h"
#include "../ai/playerbot/ServerFacade.h"
#include "../ai/playerbot/TravelMgr.h"
#include "../ai/playerbot/WorldPosition.h"
#include "../ai/playerbot/policy/rpg/WorkIdlePolicy.h"
#include "../ai/playerbot/strategy/values/TravelValues.h"
#include "../commands/BotCommandHandlers.h"
#include "../host/ModuleLog.h"
#include "ServiceTrip.h"

#include "Chat/Channel.h"
#include "Chat/ChannelMgr.h"
#include "Group/Group.h"
#include "ObjectAccessor.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "QuestDef.h"
#include "SharedDefines.h"
#include "SocialMgr.h"
#include "World.h"
#include "WorldSession.h"

#include <algorithm>
#include <atomic>
#include <mutex>
#include <optional>
#include <unordered_set>
#include <utility>

namespace TortoiseBots
{

using namespace OpenGroup;
using ServiceTrip::ReadSetting;
using ServiceTrip::TargetOf;
using ServiceTrip::Wake;

namespace
{

using Crew = OpenGroupService::Crew;

constexpr char const* kReason = "open-group";
constexpr uint32_t kErrandMs = 5000;      // between two looks at bags and gear
constexpr uint32_t kNoGoalMs = 60 * 1000; // before two bots without a target for both are looked at again
constexpr size_t kMaxPoints = 20;         // spawn points checked in one search

// What the hook saw. Written from any map's thread, read by Update; never locked across a call out.
struct Note
{
    uint32_t bot = 0;
    bool death = false; // its own; else a kill
    bool elite = false;
};
struct Notes
{
    std::mutex lock;
    std::atomic<uint32_t> size{0};
    std::unordered_set<uint32_t> bots; // of the open pairs
    std::vector<Note> seen;
};
Notes s_notes; // T4: own mutex
std::atomic<uint32_t> s_holds{0}; // CountOpenGroup: a pair from before the join until after the parting, an event helper

void Watch(uint32_t guid, bool on)
{
    std::lock_guard<std::mutex> guard(s_notes.lock);
    if (on)
        s_notes.bots.insert(guid);
    else
        s_notes.bots.erase(guid);
    s_notes.size.store(static_cast<uint32_t>(s_notes.bots.size()), std::memory_order_release);
}

void AddNote(Note const& note)
{
    std::lock_guard<std::mutex> guard(s_notes.lock);
    if (s_notes.bots.count(note.bot))
        s_notes.seen.push_back(note);
}

// Innkeepers and flight masters: where one is, there is a town. Listed once, from the loaded world data.
std::vector<ai::WorldPosition>& TownSpots()
{
    static std::vector<ai::WorldPosition> s_spots; // T4: world-thread
    static bool s_listed = false;                  // T4: world-thread
    if (s_listed)
        return s_spots;
    s_listed = true;
    uint32_t const startMs = WorldTimer::getMSTime();
    for (auto const* spawn : ai::WorldPosition().GetCreaturesNear())
    {
        CreatureInfo const* const info = spawn ? sObjectMgr.GetCreatureTemplate(spawn->second.creature_id[0]) : nullptr;
        if (!info || (info->flags_extra & CREATURE_FLAG_EXTRA_INVISIBLE) ||
            !(info->npc_flags & (UNIT_NPC_FLAG_INNKEEPER | UNIT_NPC_FLAG_FLIGHTMASTER)))
            continue;
        ai::WorldPosition const pos(spawn);
        if (pos.isValid() && pos.isOverworld())
            s_spots.push_back(pos);
    }
    TB_LOG_BASIC("TortoiseBots: open groups list %u town spots, %u ms", static_cast<uint32_t>(s_spots.size()),
        WorldTimer::getMSTimeDiff(startMs, WorldTimer::getMSTime()));
    return s_spots;
}

bool InTown(::Player* bot, uint32_t townYards)
{
    if (bot->GetRestType() != REST_TYPE_NO)
        return true;
    // The zone's flag too: some districts lack it.
    for (uint32_t const id : { bot->GetAreaId(), bot->GetZoneId() })
        if (AreaEntry const* const area = AreaEntry::GetById(id))
            if (area->Flags & (AREA_FLAG_CAPITAL | AREA_FLAG_SLAVE_CAPITAL))
                return true;
    for (ai::WorldPosition& spot : TownSpots())
        if (YardsTo(bot, spot) <= static_cast<float>(townYards))
            return true;
    return false;
}

// How far the bot is with a quest: over all its creatures and items.
struct Progress
{
    uint32_t have = 0, need = 0;
};
Progress ProgressOf(::Player* bot, uint32_t questId)
{
    Progress p;
    Quest const* const quest = sObjectMgr.GetQuestTemplate(questId);
    if (!quest)
        return p;
    auto const& all = bot->getQuestStatusMap();
    auto const it = all.find(questId);
    bool const rewarded = bot->GetQuestRewardStatus(questId); // its items are gone
    for (uint32_t i = 0; i < QUEST_OBJECTIVES_COUNT; ++i)
    {
        uint32_t const kills = quest->ReqCreatureOrGOCount[i], items = quest->ReqItemId[i] ? quest->ReqItemCount[i] : 0;
        p.need += kills + items;
        if (rewarded)
            p.have += kills + items;
        else if (it != all.end())
            p.have += std::min<uint32_t>(it->second.m_creatureOrGOcount[i], kills) +
                (items ? std::min<uint32_t>(bot->GetItemCount(quest->ReqItemId[i]), items) : 0);
    }
    return p;
}

// Does the bot still need creatures or items for this objective? Whether the item drops from a creature is up to the
// travel table (PickGoal).
bool Needs(::Player* bot, uint32_t questId, uint32_t i)
{
    Quest const* const quest = sObjectMgr.GetQuestTemplate(questId);
    auto const& all = bot->getQuestStatusMap();
    auto const it = all.find(questId);
    if (!quest || it == all.end() || it->second.m_status != QUEST_STATUS_INCOMPLETE)
        return false;
    if (quest->ReqCreatureOrGOId[i] > 0 && !quest->ReqSpell[i] &&
        it->second.m_creatureOrGOcount[i] < quest->ReqCreatureOrGOCount[i])
        return true;
    return quest->ReqItemId[i] && bot->GetItemCount(quest->ReqItemId[i]) < quest->ReqItemCount[i];
}

bool NeedsAny(::Player* bot, uint32_t questId)
{
    for (uint32_t i = 0; i < QUEST_OBJECTIVES_COUNT; ++i)
        if (Needs(bot, questId, i))
            return true;
    return false;
}

std::vector<uint32_t> NeedsOf(::Player* bot)
{
    std::vector<uint32_t> keys;
    for (auto const& entry : bot->getQuestStatusMap())
        if (entry.second.m_status == QUEST_STATUS_INCOMPLETE) // the open ones; the rest are done or dropped
            for (uint32_t i = 0; i < QUEST_OBJECTIVES_COUNT; ++i)
                if (Needs(bot, entry.first, i))
                    keys.push_back(ObjectiveKey(entry.first, i));
    std::sort(keys.begin(), keys.end());
    return keys;
}

// A row in bot_events.csv, and the same line in the server log.
void Say(::Player* bot, char const* what, uint32_t id, std::string const& text)
{
    TB_LOG_BASIC("TortoiseBots: open group %s %s", what, text.c_str());
    ::PlayerbotAI* const ai = AiOf(bot);
    if (ai && sPlayerbotAIConfig.hasLog("bot_events.csv"))
        sPlayerbotAIConfig.logEvent(ai, "OpenGroup", std::string(what), std::to_string(id), text);
}

// Adds the destination's spawn points that all may go to, without the used ones. x, y: the player.
template <class Goal>
void AddGoals(std::vector<Goal>& goals, Crew const& bots, ai::TravelDestination* destination, uint32_t objective, float x, float y,
    std::vector<ai::WorldPosition*> const& used, float reach)
{
    for (ai::WorldPosition* const point : destination->GetPoints())
    {
        if (!point || std::find(used.begin(), used.end(), point) != used.end() ||
            std::any_of(bots.begin(), bots.end(), [&](::Player* bot) { return YardsTo(bot, *point) > reach; }))
            continue;
        Goal goal;
        goal.destination = destination;
        goal.point = point;
        goal.objective = objective;
        goal.yards = TownDuel::Distance2d(point->getX(), point->getY(), x, y);
        goals.push_back(goal);
    }
}
// The one nearest the player that fits the level of all.
template <class Goal>
std::optional<Goal> BestGoal(std::vector<Goal>& goals, Crew const& bots, uint32_t purpose)
{
    std::sort(goals.begin(), goals.end(), [](Goal const& l, Goal const& r) { return l.yards < r.yards; });
    std::vector<ai::PlayerTravelInfo> infos;
    for (::Player* const bot : bots)
        infos.emplace_back(bot);
    for (size_t i = 0; i < goals.size() && i < kMaxPoints; ++i)
        if (std::all_of(infos.begin(), infos.end(),
                [&](ai::PlayerTravelInfo const& info) { return ai::TravelMgr::IsLocationLevelValid(*goals[i].point, info, purpose); }))
            return goals[i];
    return std::nullopt;
}

// The spawn point all may go to and that is nearest the player, of what they still need of the quest: first what all
// need, then what some need. used: points tried already.
template <class Goal>
std::optional<Goal> PickGoal(Crew const& bots, uint32_t questId, float x, float y, std::vector<ai::WorldPosition*> const& used,
    Settings const& s)
{
    uint32_t const purpose = static_cast<uint32_t>(ai::TravelDestinationPurpose::QuestAllObjective);
    float const reach = static_cast<float>(s.targetYards);
    ai::PlayerTravelInfo const leader(bots[0]);
    auto const destinations = MaNGOS::Singleton<ai::TravelMgr>::Instance().GetDestinations(leader, purpose,
        { static_cast<int32>(questId) }, true, reach);
    for (bool const all : { true, false })
    {
        std::vector<Goal> goals;
        for (ai::TravelDestination* const destination : destinations)
        {
            auto* const quest = dynamic_cast<ai::QuestObjectiveTravelDestination*>(destination);
            CreatureInfo const* const creature = quest && quest->GetEntry() > 0 ? quest->GetCreatureInfo() : nullptr;
            if (!creature || quest->GetQuestId() != questId || creature->rank != CREATURE_ELITE_NORMAL ||
                (creature->npc_flags & UNIT_NPC_FLAG_VENDOR))
                continue;
            uint32_t const objective = quest->GetObjective();
            if (objective >= QUEST_OBJECTIVES_COUNT)
                continue;
            size_t const need = static_cast<size_t>(std::count_if(bots.begin(), bots.end(),
                [&](::Player* bot) { return Needs(bot, questId, objective); }));
            if (all ? need != bots.size() : !need || need == bots.size())
                continue;
            if (std::all_of(bots.begin() + 1, bots.end(),
                    [&](::Player* bot) { return destination->IsPossible(ai::PlayerTravelInfo(bot)); }))
                AddGoals(goals, bots, destination, objective, x, y, used, reach);
        }
        if (auto const goal = BestGoal(goals, bots, purpose))
            return goal;
    }
    return std::nullopt;
}

// Another spawn point of the creatures an area group grinds.
template <class Goal>
std::optional<Goal> PickAreaGoal(Crew const& bots, ai::TravelDestination* destination, float x, float y,
    std::vector<ai::WorldPosition*> const& used, Settings const& s)
{
    std::vector<Goal> goals;
    AddGoals(goals, bots, destination, 0, x, y, used, static_cast<float>(s.targetYards));
    return BestGoal(goals, bots, static_cast<uint32_t>(ai::TravelDestinationPurpose::Grind));
}

// The bot's own grinding trip, or nullptr.
ai::TravelTarget* GrindTrip(::PlayerbotAI* ai)
{
    ai::TravelTarget* const target = ai ? TargetOf(ai) : nullptr;
    return target && target->IsActive() && target->GetDestination() && target->getPosition() &&
        target->GetDestination()->GetPurpose() == ai::TravelDestinationPurpose::Grind ? target : nullptr;
}

// What the matching rules look at, for a bot or a player.
Candidate CandidateOf(::Player* player)
{
    Candidate c;
    c.guid = player->GetGUIDLow();
    c.side = SideOf(player);
    c.level = player->GetLevel();
    c.map = player->GetMapId();
    c.x = player->GetPositionX();
    c.y = player->GetPositionY();
    return c;
}
Candidate BotCandidateOf(::Player* bot)
{
    Candidate c = CandidateOf(bot);
    c.role = ::PlayerbotAI::IsTank(bot) ? Role::Tank : ::PlayerbotAI::IsHeal(bot) ? Role::Heal : Role::Damage;
    c.needs = NeedsOf(bot);
    return c;
}

BotText BotTextOf(::Player* bot, uint32_t quest)
{
    BotText text;
    text.name = bot->GetName();
    text.level = bot->GetLevel();
    text.side = SideOf(bot);
    if (quest)
    {
        Progress const progress = ProgressOf(bot, quest);
        text.progressFrom = text.progressTo = progress.have;
        text.progressNeed = progress.need;
    }
    return text;
}

// The General channel of the zone the player is on: the client joins "General - <zone>", no other. nullptr: nobody is on
// it, so the player left it or its client has another name for the zone. (Who is on it, the core does not tell.)
::Channel* GeneralOf(::Player* player)
{
    AreaEntry const* const zone = AreaEntry::GetById(player->GetZoneId());
    ::ChannelMgr* const channels = zone && zone->Name ? channelMgr(player->GetTeam()) : nullptr;
    ::Channel* const channel = channels ? channels->GetChannel(std::string("General - ") + zone->Name, nullptr, false) : nullptr;
    return channel && channel->GetNumPlayers() ? channel : nullptr;
}

// Two bots, in either order.
uint64_t CoupleOf(uint32_t a, uint32_t b) { return (static_cast<uint64_t>(std::min(a, b)) << 32) | std::max(a, b); }

// Group loot again (or whatever it was) in a party that lives on without us, unless somebody has changed it since.
void GiveLootBack(::Group* group, int method)
{
    if (group->GetLootMethod() != FREE_FOR_ALL || method == static_cast<int>(FREE_FOR_ALL))
        return;
    group->SetLootMethod(static_cast<LootMethod>(method));
    group->SendUpdate();
}

// The nearest player or test anchor on the bot's map, or nullptr.
template <class Near>
Near const* NearestOf(std::vector<Near> const& players, ::Player const* bot, float& yards)
{
    Near const* found = nullptr;
    for (Near const& player : players)
    {
        float const d = YardsTo(bot, player.map, player.x, player.y);
        if (player.map == bot->GetMapId() && (!found || d < yards))
        {
            yards = d;
            found = &player;
        }
    }
    return found;
}

// Of the bots, the one nearest a player. -1: none on their map.
template <class Near>
int PlayerYards(std::vector<Near> const& players, Crew const& bots)
{
    int nearest = -1;
    for (::Player* const bot : bots)
    {
        float yards = 0.0f;
        if (bot && bot->IsInWorld() && NearestOf(players, bot, yards) && (nearest < 0 || yards < nearest))
            nearest = static_cast<int>(yards);
    }
    return nearest;
}

// Still in the pair's own party?
bool InOurParty(::Player* bot, uint32_t groupId)
{
    ::Group* const group = bot->GetGroup();
    return group && group->GetId() == groupId;
}

// The unit as an elite, or nullptr.
::Creature* EliteOf(::Unit* unit)
{
    ::Creature* const creature = unit ? unit->ToCreature() : nullptr;
    CreatureInfo const* const info = creature ? creature->GetCreatureInfo() : nullptr;
    return info && info->rank != CREATURE_ELITE_NORMAL && info->rank != CREATURE_ELITE_RARE ? creature : nullptr;
}

// The elites after the bot or its pet.
void AddElitesOn(::Player* bot, std::vector<uint32_t>& elites)
{
    for (::Unit* const unit : { static_cast<::Unit*>(bot), static_cast<::Unit*>(bot->GetPet()) })
        if (unit)
            for (::Unit* const attacker : unit->GetAttackers())
                if (::Creature* const elite = EliteOf(attacker))
                    elites.push_back(elite->GetGUIDLow());
}

// Stops at the first thing that rules the bot out (SkipOf asks in the same order), the dear ones last.
Facts FactsOf(::Player* bot, ::PlayerbotAI* ai, uint32_t townYards)
{
    Facts f;
    uint32_t const guid = bot->GetGUIDLow();
    f.present = Present(bot) && bot->IsAlive() && !bot->GetTransport() && !BotManager::Instance().IsFarParked(guid);
    if (!f.present)
        return f;
    f.grouped = bot->GetGroup() || bot->GetGroupInvite();
    f.owned = !BotActivityLeaseManager::Instance().IsAvailableForBackground(guid) || TakenByOthers(bot) || bot->GetTradeData() ||
        DowntimeService::IsDowntimeActive(ai);
    if (f.grouped || f.owned)
        return f;
    f.town = InTown(bot, townYards);
    f.fighting = sServerFacade.IsInCombat(bot) || bot->m_duel;
    if (f.town)
        return f;
    ai::TravelTarget* const target = TargetOf(ai);
    f.trip = !target || target->IsForced() || target->GetStatus() == ai::TravelStatus::TRAVEL_STATUS_PREPARE ||
        (GuildOrders::IsAvailable() && GuildOrders::KeepOrderBotOnline(GuildOrders::Find(guid)));
    f.travels = ai->HasStrategy("travel", BotState::BOT_STATE_NON_COMBAT) && ai->HasStrategy("grind", BotState::BOT_STATE_NON_COMBAT);
    if (f.trip || !f.travels)
        return f;
    f.errand = NeedsErrand(ai);
    return f;
}

} // namespace

bool InOpenGroup(uint32_t guidLow)
{
    return s_holds.load(std::memory_order_acquire) != 0 &&
        BotActivityLeaseManager::Instance().GetActivity(guidLow) == BotActivity::OpenGroup;
}

void CountOpenGroup(int change)
{
    s_holds.fetch_add(static_cast<uint32_t>(change), std::memory_order_acq_rel);
}

bool HasStrongParty(::Player const* bot)
{
    return const_cast<::Player*>(bot)->GetGroup() && !InOpenGroup(bot->GetGUIDLow());
}

OpenGroupService& OpenGroupService::Instance()
{
    static OpenGroupService instance; // T4: world-thread
    return instance;
}

bool OpenGroupService::Watching()
{
    return s_notes.size.load(std::memory_order_acquire) != 0;
}

void OpenGroupService::NoteKill(uint32_t killer, bool elite)
{
    AddNote({ killer, false, elite });
}

void OpenGroupService::NoteDeath(uint32_t victim)
{
    AddNote({ victim, true, false });
}

void OpenGroupService::ReadSwitches(uint32_t nowMs)
{
    if (m_read && WorldTimer::getMSTimeDiff(m_readMs, nowMs) < 10 * 1000)
        return;
    m_readMs = nowMs;
    auto entries = sPlayerbotAIConfig.FindConfigEntries("OpenGroup");
    for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries("LivingNearRadiusYd"))
        entries.push_back(entry);
    m_settings = ReadSettings([&entries](char const* name) { return ReadSetting(entries, name, ""); });
    std::string const text = SettingsText(m_settings);
    if (!m_read || text != m_settingsText)
        TB_LOG_BASIC("TortoiseBots: run switch %s", text.c_str());
    m_settingsText = text;
    m_read = true;
}

void OpenGroupService::TakeNotes(uint32_t nowMs)
{
    std::vector<Note> seen;
    {
        std::lock_guard<std::mutex> guard(s_notes.lock);
        seen.swap(s_notes.seen);
    }
    for (Note const& note : seen)
        for (Pair& pair : m_pairs)
            for (Bot& bot : pair.bot)
            {
                if (bot.guid != note.bot)
                    continue;
                if (note.death)
                {
                    ++bot.text.deaths;
                    continue;
                }
                ++bot.text.kills;
                bot.text.eliteKills += note.elite;
                pair.killMs = nowMs;
                pair.goalSets = 0;
                if (pair.arrivedMs && pair.life.firstKillSec < 0)
                    pair.life.firstKillSec = static_cast<int>(WorldTimer::getMSTimeDiff(pair.arrivedMs, nowMs) / 1000);
            }
}

void OpenGroupService::Update(uint32_t diff)
{
    m_sinceMs += diff;
    if (m_sinceMs < 1000)
        return;
    uint32_t const passedMs = m_sinceMs;
    m_sinceMs = 0;
    uint32_t const nowMs = WorldTimer::getMSTime();
    ReadSwitches(nowMs);
    if (!m_settings.On() && m_pairs.empty())
        return;

    std::vector<Near> players;
    for (uint32_t i = 0; i < TestAnchor::Count(); ++i)
    {
        TestAnchor::Spot const& at = TestAnchor::Get(i);
        if (at.on)
            players.push_back({ (1ull << 32) + i, at.map, at.x, at.y });
    }
    for (auto const& entry : sWorld.GetAllSessions())
    {
        ::WorldSession* const session = entry.second;
        ::Player* const player = session && session->HasNetworkTransport() ? session->GetPlayer() : nullptr;
        if (player && player->IsInWorld() && !BotManager::Instance().IsBot(player->GetObjectGuid()))
            players.push_back({ player->GetGUIDLow(), player->GetMapId(), player->GetPositionX(), player->GetPositionY() });
    }

    TakeNotes(nowMs);
    for (size_t i = 0; i < m_pairs.size();)
    {
        if (Step(m_pairs[i], players, passedMs, nowMs))
            ++i;
        else
            m_pairs.erase(m_pairs.begin() + static_cast<std::ptrdiff_t>(i));
    }
    m_matchMs += passedMs;
    if (m_settings.On() && m_matchMs >= kMatchMs)
    {
        m_matchMs = 0;
        Match(players, nowMs);
    }
    SayMinute(nowMs);
}

void OpenGroupService::OnPlayerInvite(::Player* player, WorldPacket const& packet)
{
    if (!player || !s_holds.load(std::memory_order_acquire))
        return;
    WorldPacket copy(packet);
    copy.rpos(0);
    std::string name;
    copy >> name;
    ::Player* const bot = normalizePlayerName(name) ? sObjectMgr.GetPlayer(name.c_str()) : nullptr;
    if (!bot)
        return;
    uint32_t const guid = bot->GetGUIDLow();
    auto const pair = std::find_if(m_pairs.begin(), m_pairs.end(),
        [guid](Pair const& p)
        {
            return p.real && std::any_of(p.bot.begin(), p.bot.end(), [guid](Bot const& b) { return b.guid == guid; });
        });
    if (pair == m_pairs.end() || !InOurParty(bot, pair->groupId))
        return;
    // Not while another one is between two maps (BetweenMaps): the core refuses this invite, the next one goes through.
    if (std::any_of(pair->bot.begin(), pair->bot.end(), [](Bot const& b) { return BetweenMaps(b.guid); }))
        return;
    ::Group* group = player->GetGroup();
    if (group && group->isBGGroup())
        group = player->GetOriginalGroup();
    bool const mayInvite = !group || group->IsLeader(player->GetObjectGuid()) || group->IsAssistant(player->GetObjectGuid());
    if (!GivesWay(SameSide(SideOf(player), SideOf(bot)), bot->GetSocial()->HasIgnore(player->GetObjectGuid()), mayInvite,
        group && group->IsFull()))
        return;
    std::vector<Near> const players = { { player->GetGUIDLow(), player->GetMapId(), player->GetPositionX(), player->GetPositionY() } };
    uint32_t const nowMs = WorldTimer::getMSTime();
    if (GoesOnWithout(pair->bot.size()))
    {
        auto const which = std::find_if(pair->bot.begin(), pair->bot.end(), [guid](Bot const& b) { return b.guid == guid; });
        Drop(*pair, static_cast<size_t>(which - pair->bot.begin()), End::Invited, players, nowMs);
        return;
    }
    Finish(*pair, End::Invited, players, nowMs);
    m_pairs.erase(pair);
}

void OpenGroupService::SayMinute(uint32_t nowMs)
{
    if (!m_minuteMs)
        m_minuteMs = nowMs;
    if (WorldTimer::getMSTimeDiff(m_minuteMs, nowMs) < 60 * 1000)
        return;
    m_minuteMs = nowMs;
    uint32_t real = 0, oldestSec = 0;
    for (Pair const& pair : m_pairs)
    {
        real += pair.real;
        oldestSec = std::max<uint32_t>(oldestSec, WorldTimer::getMSTimeDiff(pair.startMs, nowMs) / 1000);
    }
    TB_LOG_BASIC("%s", MinuteLine(m_settings, real, static_cast<uint32_t>(m_pairs.size()) - real, oldestSec, m_minute).c_str());
    m_minute = Minute();
}

void OpenGroupService::Match(std::vector<Near> const& players, uint32_t nowMs)
{
    auto const forget = [nowMs](auto& since, uint32_t afterMs)
    {
        for (auto it = since.begin(); it != since.end();)
            it = WorldTimer::getMSTimeDiff(it->second, nowMs) >= afterMs ? since.erase(it) : std::next(it);
    };
    forget(m_restSince, kRestMs);
    forget(m_noGoalSince, kNoGoalMs);
    for (auto it = m_searched.begin(); it != m_searched.end();)
        it = WorldTimer::getMSTimeDiff(it->second.ms, nowMs) >= kNoGoalMs ? m_searched.erase(it) : std::next(it);
    forget(m_chatSince, std::max<uint32_t>(1, m_settings.chatMinutes) * 60000);
    std::fill(std::begin(m_minute.skipped), std::end(m_minute.skipped), 0u);
    if (players.empty())
        return;
    if (sWorld.GetAverageDiff() > kMaxAverageTickMs)
    {
        ++m_minute.busy;
        return;
    }
    std::vector<::Player*> bots;
    for (::Player* const bot : BotManager::Instance().GetAllBots())
        if (bot && bot->IsInWorld() && BotManager::Instance().IsRandomBot(bot->GetObjectGuid()))
            bots.push_back(bot);
    for (Near const& player : players)
        MatchAt(player, bots, nowMs);
}

uint32_t OpenGroupService::Paired() const
{
    size_t bots = 0;
    for (Pair const& pair : m_pairs)
        bots += pair.bot.size();
    return static_cast<uint32_t>(bots);
}

// At most one new pair, or a third one for a pair, around this player.
void OpenGroupService::MatchAt(Near const& player, std::vector<::Player*> const& bots, uint32_t nowMs)
{
    Crowd crowd;
    std::vector<Candidate> all;
    std::unordered_set<uint32_t> pairsHere;
    for (Pair const& pair : m_pairs)
        if (pair.nearKey == player.key)
            pairsHere.insert(pair.id);
    for (::Player* const bot : bots)
    {
        if (YardsTo(bot, player.map, player.x, player.y) > static_cast<float>(m_settings.playerYards))
            continue;
        uint32_t const guid = bot->GetGUIDLow();
        auto const own = std::find_if(m_pairs.begin(), m_pairs.end(), [guid](Pair const& pair)
        {
            return std::any_of(pair.bot.begin(), pair.bot.end(), [guid](Bot const& b) { return b.guid == guid; });
        });
        if (own != m_pairs.end())
        {
            ++crowd.there;
            ++crowd.paired;
            pairsHere.insert(own->id);
            continue;
        }
        ::PlayerbotAI* const ai = AiOf(bot);
        if (!ai)
            continue;
        Facts facts = FactsOf(bot, ai, m_settings.townYards);
        facts.rested = !m_restSince.count(guid);
        bool const area = m_settings.area != Mode::Off && FreeForArea(facts);
        facts.quest = true; // asked last, only of a bot that passes everything else
        Candidate c;
        if (area || SkipOf(facts) == Skip::None)
        {
            c = BotCandidateOf(bot);
            facts.quest = !c.needs.empty();
        }
        Skip const skip = SkipOf(facts);
        ++m_minute.skipped[static_cast<size_t>(skip)];
        crowd.there += IsThere(skip);
        c.free = skip == Skip::None;
        c.grinds = area && GrindTrip(ai);
        c.area = area && (c.grinds || facts.fighting);
        if (c.free || c.area)
            all.push_back(std::move(c));
    }
    Chat(player, all, nowMs);
    crowd.pairs = static_cast<uint32_t>(pairsHere.size());
    if (!MayAddPair(crowd, Paired(), m_settings))
        ++m_minute.capped;
    else if (MatchQuest(player, all, nowMs) || MatchArea(player, all, nowMs))
        return;
    MatchThird(player, all, crowd, nowMs);
}

// At most OpenGroupSearches target searches; two that share more quests than are left go on at the next look.
bool OpenGroupService::MatchQuest(Near const& player, std::vector<Candidate> const& all, uint32_t nowMs)
{
    if (m_settings.mode == Mode::Off)
        return false;
    uint32_t searches = m_settings.searches;
    for (OpenGroup::Match const& match : Matches(all, m_settings))
    {
        uint64_t const key = CoupleOf(all[match.a].guid, all[match.b].guid);
        Crew two = { FindBot(all[match.a].guid), FindBot(all[match.b].guid) };
        if (m_noGoalSince.count(key) || !two[0] || !two[1])
            continue;
        std::optional<Goal> best;
        auto const before = m_searched.find(key);
        uint32_t quest = 0, last = before != m_searched.end() ? before->second.quest : 0;
        bool cut = false;
        for (uint32_t const objective : match.shared)
        {
            if (QuestOf(objective) <= last) // the search looks at all objectives of a quest
                continue;
            if (!searches)
            {
                cut = true;
                break;
            }
            --searches;
            last = QuestOf(objective);
            auto const goal = PickGoal<Goal>(two, last, player.x, player.y, {}, m_settings);
            if (goal && (!best || goal->yards < best->yards))
            {
                best = goal;
                quest = last;
            }
        }
        if (!best && cut)
        {
            if (last)
                m_searched[key] = { last, nowMs };
            return false; // nobody else gets a search either; an area group does without
        }
        m_searched.erase(key);
        if (!best)
        {
            ++m_minute.noGoal;
            m_noGoalSince[key] = nowMs;
            continue;
        }
        if (YardsTo(two[1], *best->point) < YardsTo(two[0], *best->point)) // the nearer one leads
            std::swap(two[0], two[1]);
        Start(player, two, Reason::Quest, quest, *best, match.yards, nowMs);
        return true;
    }
    return false;
}

// Only when no quest pair was made. Two that share a quest come here once no target for it was found in reach. The one with the grinding trip leads and keeps it.
bool OpenGroupService::MatchArea(Near const& player, std::vector<Candidate> const& all, uint32_t nowMs)
{
    if (m_settings.area == Mode::Off)
        return false;
    auto const noTarget = [this](uint32_t a, uint32_t b) { return m_noGoalSince.count(CoupleOf(a, b)) != 0; };
    for (OpenGroup::Match const& match : Matches(all, m_settings, Reason::Area, noTarget))
    {
        Crew const two = { FindBot(all[match.a].guid), FindBot(all[match.b].guid) };
        ai::TravelTarget* const trip = two[1] ? GrindTrip(AiOf(two[0])) : nullptr;
        if (!trip)
            continue;
        Goal goal;
        goal.destination = trip->GetDestination();
        goal.point = trip->getPosition();
        goal.yards = TownDuel::Distance2d(goal.point->getX(), goal.point->getY(), player.x, player.y);
        float const reach = static_cast<float>(m_settings.targetYards);
        if (YardsTo(two[0], *goal.point) > reach || YardsTo(two[1], *goal.point) > reach ||
            !goal.destination->IsPossible(ai::PlayerTravelInfo(two[1])))
        {
            ++m_minute.noGoal;
            continue;
        }
        Start(player, two, Reason::Area, 0, goal, match.yards, nowMs);
        return true;
    }
    return false;
}

void OpenGroupService::MatchThird(Near const& player, std::vector<Candidate> const& all, Crowd const& crowd, uint32_t nowMs)
{
    for (Pair& pair : m_pairs)
    {
        if (pair.nearKey != player.key || m_settings.ModeOf(pair.reason) == Mode::Off ||
            !MayAddThird(crowd, pair.bot.size(), Paired(), m_settings))
            continue;
        ::Player* const leader = FindBot(pair.bot[0].guid);
        if (!leader || !Present(leader) || !leader->IsAlive() || (pair.real && !InOurParty(leader, pair.groupId)))
            continue;
        Candidate lead = BotCandidateOf(leader);
        lead.area = lead.grinds = pair.reason == Reason::Area;
        if (pair.reason == Reason::Quest)
            lead.needs.erase(std::remove_if(lead.needs.begin(), lead.needs.end(),
                [&pair](uint32_t key) { return QuestOf(key) != pair.quest; }), lead.needs.end());
        std::optional<size_t> const third = ThirdOf(lead, all, m_settings, pair.reason, [&](Candidate const& c)
        {
            ::Player* const bot = FindBot(c.guid);
            return bot && YardsTo(bot, *pair.goal.point) <= static_cast<float>(m_settings.targetYards) &&
                pair.goal.destination->IsPossible(ai::PlayerTravelInfo(bot));
        });
        ::Player* const member = third ? FindBot(all[*third].guid) : nullptr;
        if (!member)
            continue;
        // Asked again, right before the join.
        if (!SameSide(SideOf(leader), SideOf(member)))
        {
            ++m_minute.mixedRefused;
            continue;
        }
        Bot bot;
        bot.guid = member->GetGUIDLow();
        bot.text = BotTextOf(member, pair.quest);
        bot.sinceMs = nowMs;
        if (pair.real && !Enlist(pair, bot, leader, member))
        {
            ++m_minute.joinFailed;
            LetGo(pair, bot, nowMs);
            m_restSince[bot.guid] = nowMs;
            return;
        }
        Watch(bot.guid, true);
        pair.bot.push_back(std::move(bot));
        ++m_minute.joined;
        Say(member, "joined", pair.id, JoinedText(TextOf(pair, std::vector<Near>{ player }),
            WorldTimer::getMSTimeDiff(pair.startMs, nowMs) / 1000,
            static_cast<int>(YardsTo(leader, member->GetMapId(), member->GetPositionX(), member->GetPositionY()))));
        return;
    }
}

// One line in the player's General channel, by a bot that shares a quest with it. The bot is then left alone for kRestMs, so
// the player's invite finds it without a group.
void OpenGroupService::Chat(Near const& where, std::vector<Candidate>& all, uint32_t nowMs)
{
    auto const said = m_chatSince.find(where.key);
    uint32_t const sinceMs = said != m_chatSince.end() ? WorldTimer::getMSTimeDiff(said->second, nowMs) : 0;
    if (all.empty() || !ChatDue(said != m_chatSince.end(), sinceMs, m_settings))
        return;
    ::Player* const player = where.key >> 32 ? nullptr : FindBot(static_cast<uint32_t>(where.key)); // not for a test anchor
    if (!player || !player->IsAlive() || (player->GetGroup() && player->GetGroup()->IsFull()))
        return;
    std::vector<uint32_t> open;
    for (auto const& entry : player->getQuestStatusMap())
        if (entry.second.m_status == QUEST_STATUS_INCOMPLETE)
            open.push_back(entry.first);
    std::sort(open.begin(), open.end());
    auto const pick = PickChat(CandidateOf(player), open, all, m_settings);
    ::Player* const bot = pick ? FindBot(all[pick->bot].guid) : nullptr;
    Quest const* const quest = pick ? sObjectMgr.GetQuestTemplate(pick->quest) : nullptr;
    if (!bot || !quest)
        return;
    ::Channel* const channel = GeneralOf(player);
    if (!channel)
    {
        ++m_minute.noChannel;
        return;
    }
    // Without the member check: the bot need not be on the channel to be heard there.
    channel->AsyncSay(bot->GetObjectGuid(), ChatLine(quest->GetTitle()).c_str(), LANG_UNIVERSAL, true);
    ++m_minute.chat;
    m_chatSince[where.key] = nowMs;
    m_restSince[bot->GetGUIDLow()] = nowMs;
    all.erase(all.begin() + static_cast<std::ptrdiff_t>(pick->bot));
    Say(bot, "chat", 0, ChatText(BotTextOf(bot, 0), pick->quest, static_cast<int>(YardsTo(bot, where.map, where.x, where.y))));
}

void OpenGroupService::Start(Near const& player, Crew const& bots, Reason reason, uint32_t quest, Goal const& goal, float apart,
    uint32_t nowMs)
{
    // Asked again, right before the join.
    if (!SameSide(SideOf(bots[0]), SideOf(bots[1])))
    {
        ++m_minute.mixedRefused;
        return;
    }
    Pair pair;
    pair.id = m_nextId++;
    pair.real = !OnlyWatched(m_settings.ModeOf(reason), m_settings, urand(0, 99));
    pair.nearKey = player.key;
    pair.reason = reason;
    pair.quest = quest;
    pair.goal = goal;
    pair.startMs = pair.killMs = pair.errandMs = nowMs;
    for (::Player* const bot : bots)
    {
        Bot member;
        member.guid = bot->GetGUIDLow();
        member.text = BotTextOf(bot, quest);
        member.sinceMs = nowMs;
        pair.bot.push_back(std::move(member));
    }
    std::string const line = MatchedText(TextOf(pair, std::vector<Near>{ player }), static_cast<int>(apart),
        static_cast<int>(YardsTo(bots[0], *goal.point)));
    ++m_minute.matched;
    Say(bots[0], "matched", pair.id, line);
    if (pair.real)
    {
        CountOpenGroup(1);
        if (!Join(pair, bots))
        {
            ++m_minute.joinFailed;
            for (Bot& bot : pair.bot)
            {
                LetGo(pair, bot, nowMs);
                m_restSince[bot.guid] = nowMs;
            }
            CountOpenGroup(-1);
            Say(bots[0], "joinFailed", pair.id, line);
            return;
        }
        ++m_minute.formed;
        Say(bots[0], "formed", pair.id, line);
        SetGoal(pair, bots[0], nowMs);
    }
    for (Bot const& bot : pair.bot)
        Watch(bot.guid, true);
    m_pairs.push_back(std::move(pair));
}

bool OpenGroupService::Join(Pair& pair, Crew const& bots)
{
    ::PlayerbotAI* const ai = AiOf(bots[0]);
    if (!TargetOf(ai) || !TargetOf(AiOf(bots[1])))
        return false;
    // The claim first: with it the bots' own rules leave the party alone (KeepsGroup).
    pair.bot[0].strategies = StrategiesOf(ai);
    if (!BotActivityLeaseManager::Instance().TryAcquire(pair.bot[0].guid, BotActivity::OpenGroup, kLeaseMs) ||
        !Enlist(pair, pair.bot[1], bots[0], bots[1]))
        return false;
    ::Group* const group = bots[0]->GetGroup();
    if (!group->IsLeader(bots[0]->GetObjectGuid()))
        return false;
    // Free for all, through the loot window's own handler: no rolls, whoever loots it has it.
    pair.lootBefore = static_cast<int>(group->GetLootMethod());
    int const threshold = std::max(RemoteCommander::kThresholdMin,
        std::min(RemoteCommander::kThresholdMax, static_cast<int>(group->GetLootThreshold())));
    WorldPacket packet;
    packet << uint32(RemoteCommander::kLootFfa);
    packet << ObjectGuid();
    packet << uint32(threshold);
    bots[0]->GetSession()->HandleLootMethodOpcode(packet);
    return true;
}

bool OpenGroupService::Enlist(Pair& pair, Bot& bot, ::Player* leader, ::Player* member)
{
    ::PlayerbotAI* const ai = AiOf(member);
    if (!TargetOf(ai))
        return false;
    bot.strategies = StrategiesOf(ai);
    if (!BotActivityLeaseManager::Instance().TryAcquire(bot.guid, BotActivity::OpenGroup, kLeaseMs))
        return false;
    bool const joined = BotCommands::JoinBotToLeadGroup(leader, member);
    if (!pair.groupId)
        pair.groupId = leader->GetGroup() ? leader->GetGroup()->GetId() : 0;
    if (!joined || !InOurParty(member, pair.groupId))
        return false;
    // It has no trip of its own: it goes where the leader goes.
    ServiceTrip::DropOld(ai, TargetOf(ai));
    ServiceTrip::Clear(ai, TargetOf(ai));
    if (!ai->HasStrategy("wander", BotState::BOT_STATE_NON_COMBAT) && !ai->HasStrategy("follow", BotState::BOT_STATE_NON_COMBAT))
    {
        ai->ChangeStrategy("+wander", BotState::BOT_STATE_NON_COMBAT);
        bot.wander = true;
    }
    Wake(ai);
    return true;
}

// The leader's trip: a forced one, so no search replaces it; the bot goes there the way it goes anywhere, and works there.
void OpenGroupService::SetGoal(Pair& pair, ::Player* leader, uint32_t nowMs)
{
    ::PlayerbotAI* const ai = AiOf(leader);
    ai::TravelTarget* const target = TargetOf(ai);
    if (!target)
        return;
    target->SetTarget(pair.goal.destination, pair.goal.point);
    target->SetForced(true);
    ServiceTrip::DropOld(ai, target);
    ServiceTrip::ForgetFlags(ai);
    ai::AiObjectContext* const context = ai->GetAiObjectContext();
    context->GetValue<time_t>("manual time", ai::WorkIdleAnchorKey())->Set(time_t(0));
    context->GetValue<ai::GuidPosition>("rpg target")->Reset();
    if (!sServerFacade.IsInCombat(leader)) // an area group may begin in the middle of a fight
        context->GetValue<ObjectGuid>("attack target")->Set(ObjectGuid());
    pair.pointMs = 0;
    // Recorded, so nobody takes the forced trip for one left behind.
    uint32_t const minutes = pair.reason == Reason::Area ? m_settings.areaMinutes : m_settings.minutes;
    uint32_t const maxMs = std::min<uint32_t>(Overrides::kGoMaxMs, minutes * 60000 + kLeaseMs);
    if (Overrides::Service::Instance().Register(pair.bot[0].guid, leader->GetName(), Overrides::Owner::Go, kReason, nowMs, maxMs))
        ai->ChangeStrategy("-travel once", BotState::BOT_STATE_NON_COMBAT);
    if (std::find(pair.used.begin(), pair.used.end(), pair.goal.point) == pair.used.end())
    {
        pair.used.push_back(pair.goal.point);
        ++pair.life.points;
    }
    Wake(ai);
}

// Keeps the leader on the quest: its trip lost, the objective done, or nothing killed here for a while.
void OpenGroupService::Lead(Pair& pair, Crew const& bots, std::vector<Near> const& players, uint32_t nowMs)
{
    ::Player* const leader = bots[0];
    ai::TravelTarget* const target = TargetOf(AiOf(leader));
    if (!target || !leader->IsAlive() || sServerFacade.IsInCombat(leader))
        return;
    bool const area = pair.reason == Reason::Area;
    bool const needed = area || std::any_of(bots.begin(), bots.end(),
        [&pair](::Player* bot) { return Needs(bot, pair.quest, pair.goal.objective); });
    bool const quiet = pair.pointMs && WorldTimer::getMSTimeDiff(pair.pointMs, nowMs) >= kNextPointMs &&
        WorldTimer::getMSTimeDiff(pair.killMs, nowMs) >= kNextPointMs;
    if (!needed || quiet)
    {
        if (pair.pickMs && WorldTimer::getMSTimeDiff(pair.pickMs, nowMs) < kErrandMs)
            return;
        // One that is dead or lost has no say in the goal; its own clock ends its time in the group.
        Crew there = { leader };
        for (::Player* const bot : bots)
            if (bot != leader && bot->IsAlive() && YardsTo(bot, leader->GetMapId(), leader->GetPositionX(),
                    leader->GetPositionY()) <= static_cast<float>(m_settings.loseYards))
                there.push_back(bot);
        float yards = 0.0f;
        Near const* const player = NearestOf(players, leader, yards);
        float const x = player ? player->x : leader->GetPositionX();
        float const y = player ? player->y : leader->GetPositionY();
        auto const pick = [&]
        {
            return area ? PickAreaGoal<Goal>(there, pair.goal.destination, x, y, pair.used, m_settings) :
                PickGoal<Goal>(there, pair.quest, x, y, pair.used, m_settings);
        };
        auto goal = pick();
        if (!goal)
        {
            pair.used.clear(); // all tried once: from the start
            goal = pick();
        }
        pair.noTarget = !goal && there.size() == bots.size(); // else once more when they are all back
        pair.pickMs = goal ? 0 : std::max<uint32_t>(1, nowMs);
        if (!goal)
            return;
        pair.goal = *goal;
        SetGoal(pair, leader, nowMs);
        return;
    }
    if (!target->IsForced() || !target->IsActive() || target->GetDestination() != pair.goal.destination ||
        target->getPosition() != pair.goal.point)
    {
        ++pair.goalSets;
        SetGoal(pair, leader, nowMs);
    }
}

bool OpenGroupService::Step(Pair& pair, std::vector<Near> const& players, uint32_t passedMs, uint32_t nowMs)
{
    BotActivityLeaseManager& leases = BotActivityLeaseManager::Instance();
    // Before everything else, the switch too: while one is between two maps, no end could take the party back (BetweenMaps).
    bool between = false;
    for (Bot& bot : pair.bot)
        if (BetweenMaps(bot.guid))
        {
            bot.goneMs += passedMs;
            between = between || bot.goneMs < kBetweenMs;
        }
    if (between)
    {
        if (pair.real)
            for (Bot const& bot : pair.bot)
                leases.TryAcquire(bot.guid, BotActivity::OpenGroup, kLeaseMs); // another's claim stays
        pair.elitesOn.clear();
        return true;
    }
    EndFacts facts;
    facts.reason = pair.reason;
    facts.real = pair.real;
    facts.ageMs = WorldTimer::getMSTimeDiff(pair.startMs, nowMs);
    // Set back to counting: the real ones part, the watched ones go on.
    Mode const mode = m_settings.ModeOf(pair.reason);
    if (mode == Mode::Off || (pair.real && mode != Mode::Form))
    {
        Finish(pair, End::Off, players, nowMs);
        return false;
    }

    // First what holds for one of them alone: in a three the others go on without it.
    bool const errands = pair.real && WorldTimer::getMSTimeDiff(pair.errandMs, nowMs) >= kErrandMs;
    if (errands)
        pair.errandMs = nowMs;
    ::Player* const leader = FindBot(pair.bot[0].guid);
    bool const leaderThere = leader && Present(leader);
    bool allFree = true, theirs = false; // theirs: a player or a stranger is in the party
    for (Bot const& bot : pair.bot)
    {
        ::Player* const player = FindBot(bot.guid);
        if (!player)
            continue;
        allFree = allFree && player->IsAlive() && !sServerFacade.IsInCombat(player);
        if (pair.real && InOurParty(player, pair.groupId))
            theirs = theirs || WithRealPlayer(player) || player->GetGroup()->GetMembersCount() > pair.bot.size();
    }
    std::vector<EndFacts> own;
    for (Bot& bot : pair.bot)
    {
        EndFacts f;
        f.real = pair.real;
        ::Player* const player = FindBot(bot.guid);
        ::PlayerbotAI* const ai = AiOf(player);
        f.offline = !ai;
        if (!ai)
        {
            own.push_back(f);
            continue;
        }
        bool const present = Present(player);
        f.goneMs = bot.goneMs = present ? 0 : bot.goneMs + passedMs;
        f.taken = TakenByOthers(player) ||
            (pair.real ? leases.GetActivity(bot.guid) != BotActivity::OpenGroup || !InOurParty(player, pair.groupId) :
                !leases.IsAvailableForBackground(bot.guid) || player->GetGroup());
        bool const dead = !player->IsAlive();
        if (dead && !bot.dead)
            bot.deadSinceMs = nowMs;
        bot.dead = dead;
        if (dead)
        {
            f.deadMs = WorldTimer::getMSTimeDiff(bot.deadSinceMs, nowMs);
            pair.life.deadMaxSec = std::max(pair.life.deadMaxSec, f.deadMs / 1000);
        }
        if (player != leader && present && leaderThere)
            bot.lostMs = LostMs(bot.lostMs, passedMs,
                YardsTo(player, leader->GetMapId(), leader->GetPositionX(), leader->GetPositionY()),
                leader->IsAlive() && !sServerFacade.IsInCombat(leader) && !dead && !sServerFacade.IsInCombat(player), m_settings);
        f.lostMs = bot.lostMs;
        if (errands)
            bot.errand = NeedsErrand(ai);
        f.errand = bot.errand && allFree; // not in the middle of a fight
        own.push_back(f);
    }
    for (size_t i = pair.bot.size(); !theirs && i-- > 0;)
        if (End const end = EndOf(own[i], m_settings); end != End::None && GoesOnWithout(pair.bot.size()))
        {
            Drop(pair, i, end, players, nowMs);
            return true; // the other two: at the next look
        }

    Crew bots;
    for (size_t i = 0; i < pair.bot.size(); ++i)
    {
        bots.push_back(FindBot(pair.bot[i].guid));
        facts.offline = facts.offline || own[i].offline;
        facts.taken = facts.taken || own[i].taken;
        facts.errand = facts.errand || own[i].errand;
        facts.goneMs = std::max(facts.goneMs, own[i].goneMs);
        facts.deadMs = std::max(facts.deadMs, own[i].deadMs);
        facts.lostMs = std::max(facts.lostMs, own[i].lostMs);
    }
    if (facts.offline)
    {
        Finish(pair, End::Offline, players, nowMs);
        return false;
    }
    bool present = true;
    for (::Player* const bot : bots)
    {
        present = present && Present(bot);
        if (!pair.real || !InOurParty(bot, pair.groupId))
            continue;
        facts.player = facts.player || WithRealPlayer(bot);
        facts.taken = facts.taken || bot->GetGroup()->GetMembersCount() != bots.size(); // a stranger in it
    }
    facts.done = pair.reason == Reason::Quest &&
        std::none_of(bots.begin(), bots.end(), [&pair](::Player* bot) { return NeedsAny(bot, pair.quest); });
    if (End const end = EndOf(facts, m_settings); end != End::None)
    {
        Finish(pair, end, players, nowMs);
        return false;
    }
    if (pair.real) // another's claim has ended it above, so this only renews ours
        for (Bot const& bot : pair.bot)
            leases.TryAcquire(bot.guid, BotActivity::OpenGroup, kLeaseMs);
    if (!present)
    {
        pair.elitesOn.clear();
        return true;
    }

    std::vector<uint32_t> elitesOn;
    for (::Player* const bot : bots)
        AddElitesOn(bot, elitesOn);
    auto const has = [](std::vector<uint32_t> const& list, uint32_t guid)
    {
        return std::find(list.begin(), list.end(), guid) != list.end();
    };
    bool allAlive = true;
    float apart = 0.0f; // the one farthest from the leader
    for (size_t i = 0; i < bots.size(); ++i)
    {
        Bot& bot = pair.bot[i];
        allAlive = allAlive && !bot.dead;
        apart = std::max(apart, YardsTo(bots[0], bots[i]->GetMapId(), bots[i]->GetPositionX(), bots[i]->GetPositionY()));
        ::Creature* const elite = EliteOf(bots[i]->GetVictim());
        if (!elite || has(bot.elites, elite->GetGUIDLow()))
            continue;
        uint32_t const guid = elite->GetGUIDLow();
        bool const helps = std::any_of(pair.bot.begin(), pair.bot.end(), [&](Bot const& b) { return &b != &bot && has(b.elites, guid); });
        bot.elites.push_back(guid);
        ++bot.text.eliteFights;
        Say(bots[i], "eliteFight", pair.id, EliteText(pair.id, pair.real, bot.text, elite->GetEntry(), elite->GetLevel(),
            BeganOf(helps, has(pair.elitesOn, guid), has(elitesOn, guid))));
    }
    pair.elitesOn.swap(elitesOn);

    if (!pair.arrivedMs && pair.goal.destination->DistanceTo(ai::WorldPosition(bots[0])) <= kArriveYards)
    {
        pair.arrivedMs = nowMs;
        pair.killMs = nowMs; // the stall clock starts here
        pair.life.arrivedSec = static_cast<int>(facts.ageMs / 1000);
    }
    if (!pair.pointMs && YardsTo(bots[0], *pair.goal.point) <= kArriveYards)
        pair.pointMs = nowMs;
    ++pair.life.looks;
    int const playerYards = PlayerYards(players, bots);
    pair.life.inSight += playerYards >= 0 && playerYards <= static_cast<int>(m_settings.playerYards);
    if (pair.arrivedMs && allAlive)
    {
        ++pair.life.atTarget;
        pair.life.together += apart <= kTogetherYards;
    }
    if (pair.real)
        Lead(pair, bots, players, nowMs);
    facts.noTarget = pair.noTarget;
    facts.goalSets = pair.goalSets;
    facts.arrived = pair.arrivedMs != 0;
    facts.idleMs = WorldTimer::getMSTimeDiff(pair.killMs, nowMs);
    if (End const end = EndOf(facts, m_settings); end != End::None)
    {
        Finish(pair, end, players, nowMs);
        return false;
    }
    return true;
}

// Takes back what this service left on the bot, and only that.
void OpenGroupService::LetGo(Pair& pair, Bot& bot, uint32_t nowMs)
{
    Overrides::Record record;
    if (Overrides::Service::Instance().Find(bot.guid, record) && record.owner == Overrides::Owner::Go && record.reason == kReason)
        Overrides::Service::Instance().Release(bot.guid, Overrides::Owner::Go, Overrides::How::Exit, nowMs);
    // Fetched for each bot anew: when another one left, the core may have ended the party.
    ::Player* const player = FindBot(bot.guid);
    if (::Group* const group = player ? player->GetGroup() : nullptr; group && pair.groupId && group->GetId() == pair.groupId)
    {
        if (LeavesParty(pair.groupId, group->GetId(), WithRealPlayer(player) || BotCommands::IsBotBound(player)))
            group->RemoveMember(player->GetObjectGuid(), 0);
        else
            GiveLootBack(group, pair.lootBefore); // it is theirs now, and goes on
    }
    if (::PlayerbotAI* const ai = AiOf(player))
    {
        ai::TravelTarget* const target = TargetOf(ai);
        if (target && target->IsForced() && target->GetDestination() == pair.goal.destination && target->getPosition() == pair.goal.point)
            ServiceTrip::Clear(ai, target);
        if (bot.wander)
            ai->ChangeStrategy("-wander", BotState::BOT_STATE_NON_COMBAT);
        if (BotActivityLeaseManager::Instance().GetActivity(bot.guid) == BotActivity::OpenGroup)
            Wake(ai);
    }
    bot.wander = false;
    BotActivityLeaseManager::Instance().Release(bot.guid, BotActivity::OpenGroup); // another's lease stays
}

// One of three goes, the other two go on. When the leader goes, the core has named another one, and that one gets the goal.
void OpenGroupService::Drop(Pair& pair, size_t which, End end, std::vector<Near> const& players, uint32_t nowMs)
{
    Bot bot = std::move(pair.bot[which]);
    pair.bot.erase(pair.bot.begin() + static_cast<std::ptrdiff_t>(which));
    Watch(bot.guid, false);
    ::Player* const player = FindBot(bot.guid);
    if (player && pair.quest)
        bot.text.progressTo = ProgressOf(player, pair.quest).have;
    char const* strategies = "-";
    if (pair.real)
    {
        LetGo(pair, bot, nowMs);
        if (::PlayerbotAI* const ai = AiOf(player))
            strategies = StrategiesOf(ai) == bot.strategies ? "same" : "changed";
    }
    m_restSince[bot.guid] = nowMs;
    ++m_minute.left;

    // The two that stay. One that is offline was out of LetGo's reach: the core keeps it as a member.
    ::Player* const first = FindBot(pair.bot[0].guid);
    ::Player* const stays = first ? first : FindBot(pair.bot[1].guid);
    ::Group* const group = pair.real && stays && InOurParty(stays, pair.groupId) ? stays->GetGroup() : nullptr;
    if (ObjectGuid const guid(HIGHGUID_PLAYER, bot.guid); group && !player && group->IsMember(guid) && MayTakeOut(pair.groupId, stays))
        group->RemoveMember(guid, 0);
    bool newLeader = !which;
    if (group && pair.bot[1].guid == group->GetLeaderGuid().GetCounter())
    {
        std::swap(pair.bot[0], pair.bot[1]);
        newLeader = true;
    }
    Say(player ? player : stays, "left", pair.id, LeftText(TextOf(pair, players), bot.text, end,
        WorldTimer::getMSTimeDiff(bot.sinceMs, nowMs) / 1000, strategies));
    if (!newLeader)
        return;
    pair.bot[0].lostMs = pair.bot[1].lostMs = 0; // measured against the new leader from here
    ::Player* const leader = FindBot(pair.bot[0].guid);
    ::PlayerbotAI* const ai = pair.real ? AiOf(leader) : nullptr;
    if (!ai || !group)
        return;
    if (pair.bot[0].wander)
        ai->ChangeStrategy("-wander", BotState::BOT_STATE_NON_COMBAT);
    pair.bot[0].wander = false;
    SetGoal(pair, leader, nowMs);
}

PairText OpenGroupService::TextOf(Pair const& pair, std::vector<Near> const& players)
{
    PairText text;
    text.id = pair.id;
    text.real = pair.real;
    text.reason = pair.reason;
    text.quest = pair.quest;
    text.objective = pair.goal.objective;
    text.target = pair.goal.destination->GetEntry();
    Crew bots;
    for (Bot const& bot : pair.bot)
    {
        text.bot.push_back(bot.text);
        bots.push_back(FindBot(bot.guid));
    }
    text.playerYards = PlayerYards(players, bots);
    return text;
}

void OpenGroupService::Finish(Pair& pair, End end, std::vector<Near> const& players, uint32_t nowMs)
{
    ++m_minute.ended[static_cast<size_t>(end)];
    pair.life.seconds = WorldTimer::getMSTimeDiff(pair.startMs, nowMs) / 1000;
    for (Bot& bot : pair.bot)
    {
        Watch(bot.guid, false);
        if (::Player* const player = pair.quest ? FindBot(bot.guid) : nullptr)
            bot.text.progressTo = ProgressOf(player, pair.quest).have;
    }
    PairText const text = TextOf(pair, players);
    if (pair.real)
    {
        for (Bot& bot : pair.bot)
            LetGo(pair, bot, nowMs);
        CountOpenGroup(-1);
    }
    bool same = true, here = true;
    ::Player* speaker = nullptr;
    for (Bot const& bot : pair.bot)
    {
        m_restSince[bot.guid] = nowMs;
        ::Player* const player = FindBot(bot.guid);
        ::PlayerbotAI* const ai = AiOf(player);
        speaker = speaker ? speaker : player;
        here = here && ai;
        same = same && ai && StrategiesOf(ai) == bot.strategies;
    }
    if (pair.real && here)
        pair.life.strategies = same ? "same" : "changed";
    Say(speaker, "ended", pair.id, EndedText(text, end, pair.life));
}

} // namespace TortoiseBots
