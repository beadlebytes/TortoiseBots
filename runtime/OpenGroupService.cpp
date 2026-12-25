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

using Two = OpenGroupService::Two;

constexpr char const* kReason = "open-group";
constexpr uint32_t kErrandMs = 5000;      // between two looks at bags and gear
constexpr uint32_t kNoGoalMs = 60 * 1000; // before two bots without a target for both are looked at again
constexpr uint32_t kMaxLookups = 10;      // target searches in one look for partners, over all players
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
std::atomic<uint32_t> s_realPairs{0}; // counted from before the join until after the parting

void Watch(uint32_t a, uint32_t b, bool on)
{
    std::lock_guard<std::mutex> guard(s_notes.lock);
    for (uint32_t const guid : { a, b })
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

::Player* FindBot(uint32_t guid)
{
    return sObjectAccessor.FindPlayer(ObjectGuid(HIGHGUID_PLAYER, guid));
}

::PlayerbotAI* AiOf(::Player* bot)
{
    return bot ? PlayerbotAIStorage::Instance().GetAI(bot) : nullptr;
}

Side SideOf(::Player const* bot)
{
    return bot->GetTeam() == ALLIANCE ? Side::Alliance : bot->GetTeam() == HORDE ? Side::Horde : Side::None;
}

float YardsTo(::Player const* bot, uint32_t map, float x, float y)
{
    return bot->GetMapId() == map ? TownDuel::Distance2d(bot->GetPositionX(), bot->GetPositionY(), x, y) : 1.0e9f;
}

float YardsTo(::Player const* bot, ai::WorldPosition& point)
{
    return YardsTo(bot, point.getMapId(), point.getX(), point.getY());
}

bool Present(::Player* bot)
{
    ::Map* const map = bot->IsInWorld() ? bot->FindMap() : nullptr;
    return map && !map->Instanceable() && !bot->IsBeingTeleported() && !bot->IsTaxiFlying();
}

bool TakenByOthers(::Player* bot)
{
    return bot->InBattleGroundQueue() || HireLifecycle::Instance().IsHired(bot->GetObjectGuid()) ||
        sRandomBotFacade.IsPinnedBot(bot->GetGUIDLow()) || RunReleaseHold::HeldByRun(bot) || BotCommands::KeepsRunGroup(bot);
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

bool NeedsErrand(::PlayerbotAI* ai)
{
    ai::AiObjectContext* const context = ai->GetAiObjectContext();
    return context->GetValue<bool>("should sell")->Get() || context->GetValue<bool>("should repair")->Get();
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

std::vector<std::string> StrategiesOf(::PlayerbotAI* ai)
{
    std::vector<std::string> names;
    for (std::string_view const name : ai->GetStrategies(BotState::BOT_STATE_NON_COMBAT))
        names.emplace_back(name);
    std::sort(names.begin(), names.end());
    return names;
}

// A row in bot_events.csv, and the same line in the server log.
void Say(::Player* bot, char const* what, uint32_t id, std::string const& text)
{
    TB_LOG_BASIC("TortoiseBots: open group %s %s", what, text.c_str());
    ::PlayerbotAI* const ai = AiOf(bot);
    if (ai && sPlayerbotAIConfig.hasLog("bot_events.csv"))
        sPlayerbotAIConfig.logEvent(ai, "OpenGroup", std::string(what), std::to_string(id), text);
}

// The spawn point both may go to and that is nearest the player, of what the two still need of the quest: first what both
// need, then what one needs. used: points tried already.
template <class Goal>
std::optional<Goal> PickGoal(Two const& bots, uint32_t questId, float x, float y, std::vector<ai::WorldPosition*> const& used,
    Settings const& s)
{
    uint32_t const purpose = static_cast<uint32_t>(ai::TravelDestinationPurpose::QuestAllObjective);
    float const reach = static_cast<float>(s.targetYards);
    ai::PlayerTravelInfo const infoA(bots[0]), infoB(bots[1]);
    auto const destinations = MaNGOS::Singleton<ai::TravelMgr>::Instance().GetDestinations(infoA, purpose,
        { static_cast<int32>(questId) }, true, reach);
    for (bool const both : { true, false })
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
            bool const a = Needs(bots[0], questId, objective), b = Needs(bots[1], questId, objective);
            if ((both ? !(a && b) : a == b) || !destination->IsPossible(infoB))
                continue;
            for (ai::WorldPosition* const point : destination->GetPoints())
            {
                if (!point || std::find(used.begin(), used.end(), point) != used.end() || YardsTo(bots[0], *point) > reach ||
                    YardsTo(bots[1], *point) > reach)
                    continue;
                Goal goal;
                goal.destination = destination;
                goal.point = point;
                goal.objective = objective;
                goal.yards = TownDuel::Distance2d(point->getX(), point->getY(), x, y);
                goals.push_back(goal);
            }
        }
        std::sort(goals.begin(), goals.end(), [](Goal const& l, Goal const& r) { return l.yards < r.yards; });
        for (size_t i = 0; i < goals.size() && i < kMaxPoints; ++i)
            if (ai::TravelMgr::IsLocationLevelValid(*goals[i].point, infoA, purpose) &&
                ai::TravelMgr::IsLocationLevelValid(*goals[i].point, infoB, purpose))
                return goals[i];
    }
    return std::nullopt;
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

// Of the two bots, the one nearer a player. -1: none on their map.
template <class Near>
int PlayerYards(std::vector<Near> const& players, Two const& bots)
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

// Still in the pair's own party, just the two of them?
bool InOurParty(::Player* bot, uint32_t groupId)
{
    ::Group* const group = bot->GetGroup();
    return group && group->GetId() == groupId && group->GetMembersCount() == 2;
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

// Is a real player in the bot's party?
bool WithRealPlayer(::Player* bot)
{
    ::Group* const group = bot->GetGroup();
    for (GroupReference* it = group ? group->GetFirstMember() : nullptr; it; it = it->next())
        if (::Player* const member = it->getSource(); member && member->GetSession() && member->GetSession()->HasNetworkTransport())
            return true;
    return false;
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
    f.owned = !BotActivityLeaseManager::Instance().IsAvailableForBackground(guid) || TakenByOthers(bot) ||
        DowntimeService::IsDowntimeActive(ai);
    if (f.grouped || f.owned)
        return f;
    f.town = InTown(bot, townYards);
    f.fighting = sServerFacade.IsInCombat(bot) || bot->m_duel;
    if (f.town || f.fighting)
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
    return s_realPairs.load(std::memory_order_acquire) != 0 &&
        BotActivityLeaseManager::Instance().GetActivity(guidLow) == BotActivity::OpenGroup;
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
    if (m_settings.mode == Mode::Off && m_pairs.empty())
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
    if (m_settings.mode != Mode::Off && m_matchMs >= kMatchMs)
    {
        m_matchMs = 0;
        Match(players, nowMs);
    }
    SayMinute(nowMs);
}

void OpenGroupService::OnPlayerInvite(::Player* player, WorldPacket const& packet)
{
    if (!player || !s_realPairs.load(std::memory_order_acquire))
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
        [guid](Pair const& p) { return p.real && (p.bot[0].guid == guid || p.bot[1].guid == guid); });
    if (pair == m_pairs.end() || !InOurParty(bot, pair->groupId))
        return;
    ::Group* group = player->GetGroup();
    if (group && group->isBGGroup())
        group = player->GetOriginalGroup();
    bool const mayInvite = !group || group->IsLeader(player->GetObjectGuid()) || group->IsAssistant(player->GetObjectGuid());
    if (!GivesWay(SameSide(SideOf(player), SideOf(bot)), bot->GetSocial()->HasIgnore(player->GetObjectGuid()), mayInvite,
        group && group->IsFull()))
        return;
    Finish(*pair, End::Invited, { { player->GetGUIDLow(), player->GetMapId(), player->GetPositionX(), player->GetPositionY() } },
        WorldTimer::getMSTime());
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
    TB_LOG_BASIC("%s", MinuteLine(m_settings.mode, real, static_cast<uint32_t>(m_pairs.size()) - real, oldestSec, m_minute).c_str());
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
    uint32_t lookups = kMaxLookups;
    for (Near const& player : players)
        MatchAt(player, bots, lookups, nowMs);
}

// At most one new pair around this player.
void OpenGroupService::MatchAt(Near const& player, std::vector<::Player*> const& bots, uint32_t& lookups, uint32_t nowMs)
{
    Crowd crowd;
    std::vector<Candidate> free;
    std::unordered_set<uint32_t> pairsHere;
    for (Pair const& pair : m_pairs)
        if (pair.nearKey == player.key)
            pairsHere.insert(pair.id);
    for (::Player* const bot : bots)
    {
        if (YardsTo(bot, player.map, player.x, player.y) > static_cast<float>(m_settings.playerYards))
            continue;
        uint32_t const guid = bot->GetGUIDLow();
        auto const own = std::find_if(m_pairs.begin(), m_pairs.end(),
            [guid](Pair const& pair) { return pair.bot[0].guid == guid || pair.bot[1].guid == guid; });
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
        Candidate c;
        Facts facts = FactsOf(bot, ai, m_settings.townYards);
        facts.rested = !m_restSince.count(guid);
        facts.quest = true; // asked last, only of a bot that passes everything else
        if (SkipOf(facts) == Skip::None)
        {
            c.needs = NeedsOf(bot);
            facts.quest = !c.needs.empty();
        }
        Skip const skip = SkipOf(facts);
        ++m_minute.skipped[static_cast<size_t>(skip)];
        crowd.there += IsThere(skip);
        if (skip != Skip::None)
            continue;
        c.guid = guid;
        c.side = SideOf(bot);
        c.role = ::PlayerbotAI::IsTank(bot) ? Role::Tank : ::PlayerbotAI::IsHeal(bot) ? Role::Heal : Role::Damage;
        c.level = bot->GetLevel();
        c.map = bot->GetMapId();
        c.x = bot->GetPositionX();
        c.y = bot->GetPositionY();
        free.push_back(std::move(c));
    }
    crowd.pairs = static_cast<uint32_t>(pairsHere.size());
    if (!MayAddPair(crowd, static_cast<uint32_t>(m_pairs.size()) * 2, m_settings))
    {
        ++m_minute.capped;
        return;
    }
    for (OpenGroup::Match const& match : Matches(free, m_settings))
    {
        uint32_t const a = free[match.a].guid, b = free[match.b].guid;
        uint64_t const key = (static_cast<uint64_t>(std::min(a, b)) << 32) | std::max(a, b);
        Two two = { FindBot(a), FindBot(b) };
        if (m_noGoalSince.count(key) || !two[0] || !two[1])
            continue;
        std::optional<Goal> best;
        uint32_t quest = 0, last = 0;
        for (uint32_t const objective : match.shared)
        {
            if (QuestOf(objective) == last) // the search looks at all objectives of a quest
                continue;
            if (!lookups)
                return;
            --lookups;
            last = QuestOf(objective);
            auto const goal = PickGoal<Goal>(two, last, player.x, player.y, {}, m_settings);
            if (goal && (!best || goal->yards < best->yards))
            {
                best = goal;
                quest = last;
            }
        }
        if (!best)
        {
            ++m_minute.noGoal;
            m_noGoalSince[key] = nowMs;
            continue;
        }
        if (YardsTo(two[1], *best->point) < YardsTo(two[0], *best->point)) // the nearer one leads
            std::swap(two[0], two[1]);
        Start(player, two, quest, *best, match.yards, nowMs);
        return;
    }
}

void OpenGroupService::Start(Near const& player, Two const& bots, uint32_t quest, Goal const& goal, float apart, uint32_t nowMs)
{
    // Asked again, right before the join.
    if (!SameSide(SideOf(bots[0]), SideOf(bots[1])))
    {
        ++m_minute.mixedRefused;
        return;
    }
    Pair pair;
    pair.id = m_nextId++;
    pair.real = !OnlyWatched(m_settings, urand(0, 99));
    pair.nearKey = player.key;
    pair.quest = quest;
    pair.goal = goal;
    pair.startMs = pair.killMs = pair.errandMs = nowMs;
    PairText text;
    for (int i = 0; i < 2; ++i)
    {
        Progress const progress = ProgressOf(bots[i], quest);
        BotText& bot = pair.bot[i].text;
        pair.bot[i].guid = bots[i]->GetGUIDLow();
        bot.name = bots[i]->GetName();
        bot.level = bots[i]->GetLevel();
        bot.side = SideOf(bots[i]);
        bot.progressFrom = bot.progressTo = progress.have;
        bot.progressNeed = progress.need;
        text.bot[i] = bot;
    }
    text.id = pair.id;
    text.real = pair.real;
    text.quest = quest;
    text.objective = goal.objective;
    text.target = goal.destination->GetEntry();
    text.playerYards = PlayerYards(std::vector<Near>{ player }, bots);
    std::string const line = MatchedText(text, static_cast<int>(apart), static_cast<int>(YardsTo(bots[0], *goal.point)));
    ++m_minute.matched;
    Say(bots[0], "matched", pair.id, line);
    if (pair.real)
    {
        s_realPairs.fetch_add(1, std::memory_order_acq_rel);
        if (!Join(pair, bots))
        {
            ++m_minute.joinFailed;
            for (int i = 0; i < 2; ++i)
            {
                LetGo(pair, i, nowMs);
                m_restSince[pair.bot[i].guid] = nowMs;
            }
            s_realPairs.fetch_sub(1, std::memory_order_acq_rel);
            Say(bots[0], "joinFailed", pair.id, line);
            return;
        }
        ++m_minute.formed;
        Say(bots[0], "formed", pair.id, line);
        SetGoal(pair, bots[0], nowMs);
    }
    Watch(pair.bot[0].guid, pair.bot[1].guid, true);
    m_pairs.push_back(std::move(pair));
}

bool OpenGroupService::Join(Pair& pair, Two const& bots)
{
    ::PlayerbotAI* const ai[2] = { AiOf(bots[0]), AiOf(bots[1]) };
    if (!TargetOf(ai[0]) || !TargetOf(ai[1]))
        return false;
    // The lease first: with it the bots' own rules leave the party alone (KeepsGroup).
    for (int i = 0; i < 2; ++i)
    {
        pair.bot[i].strategies = StrategiesOf(ai[i]);
        if (!BotActivityLeaseManager::Instance().TryAcquire(pair.bot[i].guid, BotActivity::OpenGroup, kLeaseMs))
            return false;
    }
    bool const joined = BotCommands::JoinBotToLeadGroup(bots[0], bots[1]);
    ::Group* const group = bots[0]->GetGroup();
    pair.groupId = group ? group->GetId() : 0;
    if (!joined || !group || !group->IsLeader(bots[0]->GetObjectGuid()))
        return false;
    // Free for all, through the loot window's own handler: no rolls, whoever loots it has it.
    int const threshold = std::max(RemoteCommander::kThresholdMin,
        std::min(RemoteCommander::kThresholdMax, static_cast<int>(group->GetLootThreshold())));
    WorldPacket packet;
    packet << uint32(RemoteCommander::kLootFfa);
    packet << ObjectGuid();
    packet << uint32(threshold);
    bots[0]->GetSession()->HandleLootMethodOpcode(packet);

    // The other one has no trip of its own: it goes where the leader goes.
    ServiceTrip::DropOld(ai[1], TargetOf(ai[1]));
    ServiceTrip::Clear(ai[1], TargetOf(ai[1]));
    if (!ai[1]->HasStrategy("wander", BotState::BOT_STATE_NON_COMBAT) && !ai[1]->HasStrategy("follow", BotState::BOT_STATE_NON_COMBAT))
    {
        ai[1]->ChangeStrategy("+wander", BotState::BOT_STATE_NON_COMBAT);
        pair.bot[1].wander = true;
    }
    Wake(ai[1]);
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
    context->GetValue<ObjectGuid>("attack target")->Set(ObjectGuid());
    pair.pointMs = 0;
    // Recorded, so nobody takes the forced trip for one left behind.
    uint32_t const maxMs = std::min<uint32_t>(Overrides::kGoMaxMs, m_settings.minutes * 60000 + kLeaseMs);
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
void OpenGroupService::Lead(Pair& pair, Two const& bots, std::vector<Near> const& players, uint32_t nowMs)
{
    ::Player* const leader = bots[0];
    ai::TravelTarget* const target = TargetOf(AiOf(leader));
    if (!target || !leader->IsAlive() || sServerFacade.IsInCombat(leader))
        return;
    bool const needed = Needs(bots[0], pair.quest, pair.goal.objective) || Needs(bots[1], pair.quest, pair.goal.objective);
    bool const quiet = pair.pointMs && WorldTimer::getMSTimeDiff(pair.pointMs, nowMs) >= kNextPointMs &&
        WorldTimer::getMSTimeDiff(pair.killMs, nowMs) >= kNextPointMs;
    if (!needed || quiet)
    {
        float yards = 0.0f;
        Near const* const player = NearestOf(players, leader, yards);
        float const x = player ? player->x : leader->GetPositionX();
        float const y = player ? player->y : leader->GetPositionY();
        auto goal = PickGoal<Goal>(bots, pair.quest, x, y, pair.used, m_settings);
        if (!goal)
        {
            pair.used.clear(); // all tried once: from the start
            goal = PickGoal<Goal>(bots, pair.quest, x, y, pair.used, m_settings);
        }
        pair.noTarget = !goal;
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
    Two const bots = { FindBot(pair.bot[0].guid), FindBot(pair.bot[1].guid) };
    ::PlayerbotAI* const ai[2] = { AiOf(bots[0]), AiOf(bots[1]) };
    EndFacts facts;
    facts.real = pair.real;
    facts.ageMs = WorldTimer::getMSTimeDiff(pair.startMs, nowMs);
    // Set back to counting: the real ones part, the watched ones go on.
    facts.off = m_settings.mode == Mode::Off || (pair.real && m_settings.mode != Mode::Form);
    facts.offline = !ai[0] || !ai[1];
    if (facts.off || facts.offline)
    {
        Finish(pair, EndOf(facts, m_settings), players, nowMs);
        return false;
    }

    bool const present = Present(bots[0]) && Present(bots[1]);
    pair.goneMs = present ? 0 : pair.goneMs + passedMs;
    facts.goneMs = pair.goneMs;
    for (int i = 0; i < 2; ++i)
    {
        uint32_t const guid = pair.bot[i].guid;
        bool const ours = pair.real ? leases.GetActivity(guid) == BotActivity::OpenGroup && InOurParty(bots[i], pair.groupId) :
            leases.IsAvailableForBackground(guid) && !bots[i]->GetGroup();
        facts.taken = facts.taken || !ours || TakenByOthers(bots[i]);
        ::Group const* const group = pair.real ? bots[i]->GetGroup() : nullptr;
        facts.player = facts.player || (group && group->GetId() == pair.groupId && WithRealPlayer(bots[i]));
    }
    facts.done = !NeedsAny(bots[0], pair.quest) && !NeedsAny(bots[1], pair.quest);
    if (End const end = EndOf(facts, m_settings); end != End::None)
    {
        Finish(pair, end, players, nowMs);
        return false;
    }
    if (pair.real) // another's claim has ended the pair above, so this only renews ours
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
    bool bothAlive = true, bothFree = true;
    for (int i = 0; i < 2; ++i)
    {
        Bot& bot = pair.bot[i];
        bool const dead = !bots[i]->IsAlive();
        if (dead && !bot.dead)
            bot.deadSinceMs = nowMs;
        bot.dead = dead;
        if (dead)
        {
            uint32_t const deadMs = WorldTimer::getMSTimeDiff(bot.deadSinceMs, nowMs);
            facts.deadMs = std::max(facts.deadMs, deadMs);
            pair.life.deadMaxSec = std::max(pair.life.deadMaxSec, deadMs / 1000);
        }
        bothAlive = bothAlive && !dead;
        bothFree = bothFree && !dead && !sServerFacade.IsInCombat(bots[i]);
        ::Creature* const elite = EliteOf(bots[i]->GetVictim());
        if (!elite || has(bot.elites, elite->GetGUIDLow()))
            continue;
        uint32_t const guid = elite->GetGUIDLow();
        bot.elites.push_back(guid);
        ++bot.text.eliteFights;
        Say(bots[i], "eliteFight", pair.id, EliteText(pair.id, pair.real, bot.text, elite->GetEntry(), elite->GetLevel(),
            BeganOf(has(pair.bot[1 - i].elites, guid), has(pair.elitesOn, guid), has(elitesOn, guid))));
    }
    pair.elitesOn.swap(elitesOn);

    float const apart = YardsTo(bots[0], bots[1]->GetMapId(), bots[1]->GetPositionX(), bots[1]->GetPositionY());
    pair.lostMs = LostMs(pair.lostMs, passedMs, apart, bothFree, m_settings);
    facts.lostMs = pair.lostMs;
    if (pair.real && WorldTimer::getMSTimeDiff(pair.errandMs, nowMs) >= kErrandMs)
    {
        pair.errandMs = nowMs;
        pair.errand = NeedsErrand(ai[0]) || NeedsErrand(ai[1]);
    }
    facts.errand = pair.errand && bothFree; // not in the middle of a fight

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
    if (pair.arrivedMs && bothAlive)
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
void OpenGroupService::LetGo(Pair& pair, int which, uint32_t nowMs)
{
    Bot& bot = pair.bot[which];
    Overrides::Record record;
    if (Overrides::Service::Instance().Find(bot.guid, record) && record.owner == Overrides::Owner::Go && record.reason == kReason)
        Overrides::Service::Instance().Release(bot.guid, Overrides::Owner::Go, Overrides::How::Exit, nowMs);
    // Fetched for each bot anew: when the other one left, the core may have ended the party.
    ::Player* const player = FindBot(bot.guid);
    if (::Group* const group = player ? player->GetGroup() : nullptr;
        group && LeavesParty(pair.groupId, group->GetId(), WithRealPlayer(player) || BotCommands::IsBotBound(player)))
        group->RemoveMember(player->GetObjectGuid(), 0);
    if (::PlayerbotAI* const ai = AiOf(player))
    {
        ai::TravelTarget* const target = TargetOf(ai);
        if (which == 0 && target && target->IsForced() && target->GetDestination() == pair.goal.destination &&
            target->getPosition() == pair.goal.point)
            ServiceTrip::Clear(ai, target);
        if (bot.wander)
            ai->ChangeStrategy("-wander", BotState::BOT_STATE_NON_COMBAT);
        if (BotActivityLeaseManager::Instance().GetActivity(bot.guid) == BotActivity::OpenGroup)
            Wake(ai);
    }
    bot.wander = false;
    BotActivityLeaseManager::Instance().Release(bot.guid, BotActivity::OpenGroup); // another's lease stays
}

void OpenGroupService::Finish(Pair& pair, End end, std::vector<Near> const& players, uint32_t nowMs)
{
    Two const bots = { FindBot(pair.bot[0].guid), FindBot(pair.bot[1].guid) };
    ++m_minute.ended[static_cast<size_t>(end)];
    Watch(pair.bot[0].guid, pair.bot[1].guid, false);
    pair.life.seconds = WorldTimer::getMSTimeDiff(pair.startMs, nowMs) / 1000;
    PairText text;
    text.id = pair.id;
    text.real = pair.real;
    text.quest = pair.quest;
    text.objective = pair.goal.objective;
    text.target = pair.goal.destination->GetEntry();
    text.playerYards = PlayerYards(players, bots);
    for (int i = 0; i < 2; ++i)
    {
        if (bots[i])
            pair.bot[i].text.progressTo = ProgressOf(bots[i], pair.quest).have;
        text.bot[i] = pair.bot[i].text;
        if (pair.real)
            LetGo(pair, i, nowMs);
        m_restSince[pair.bot[i].guid] = nowMs;
    }
    if (pair.real)
        s_realPairs.fetch_sub(1, std::memory_order_acq_rel);
    ::PlayerbotAI* const ai[2] = { AiOf(bots[0]), AiOf(bots[1]) };
    if (pair.real && ai[0] && ai[1])
        pair.life.strategies = StrategiesOf(ai[0]) == pair.bot[0].strategies && StrategiesOf(ai[1]) == pair.bot[1].strategies ?
            "same" : "changed";
    Say(bots[0] ? bots[0] : bots[1], "ended", pair.id, EndedText(text, end, pair.life));
}

} // namespace TortoiseBots
