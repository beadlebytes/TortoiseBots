// pi-lens-ignore-file: clang:pp_file_not_found,clang:unknown_typename,clang:use_of_undeclared_identifier,clang:unknown_type_name,clang:undeclared_var_use,clang:incomplete_member_access
#include "TownDuelService.h"

#include "BotActivityLease.h"
#include "BotManager.h"
#include "BotOverrides.h"
#include "CommandedGroupQuery.h"
#include "DowntimeService.h"
#include "HireLifecycle.h"
#include "PlayerbotAIStorage.h"
#include "RunReleaseHold.h"

#include "../ai/playerbot/playerbot.h"
#include "../ai/playerbot/PlayerbotAI.h"
#include "../ai/playerbot/PlayerbotAIConfig.h"
#include "../ai/playerbot/RandomBotFacade.h"
#include "../ai/playerbot/ServerFacade.h"
#include "../ai/playerbot/TravelMgr.h"
#include "../ai/playerbot/WorldPosition.h"
#include "../ai/playerbot/strategy/values/TravelValues.h"
#include "../host/ModuleLog.h"

#include "ObjectAccessor.h"
#include "Player.h"
#include "SharedDefines.h"
#include "World.h"
#include "WorldSession.h"

#include <atomic>
#include <ctime>
#include <mutex>
#include <optional>
#include <utility>

namespace TortoiseBots
{

using namespace TownDuel;

namespace
{

constexpr uint32_t kDuelSpell = 7266; // spell_template: Duel, effect 83 with flag object 21680
constexpr uint32_t kHoldMs = 2500;    // a waiting bot's turn is put off this long, again every second
constexpr uint32_t kAnswerMs = 1500;  // both read the challenge before the countdown holds them
constexpr char const* kReason = "town-duel";

// What the hooks saw. Written from any map's thread, read by Update; never locked across a call out.
struct EndNote
{
    uint32_t winner = 0, loser = 0, type = 0;
    std::time_t duelStart = 0; // 0: it had not begun
    uint32_t petDebuffs = 0;   // taken off at once
    bool accepted = false;
};
struct DeathNote
{
    uint32_t victim = 0;
    Killer killer = Killer::None;
    std::string name;
};
struct Notes
{
    std::mutex lock;
    std::atomic<uint32_t> size{0};
    std::unordered_map<uint32_t, uint32_t> partner; // the open pairs' bots
    std::vector<EndNote> ends;
    std::vector<DeathNote> deaths;
};
Notes s_notes; // T4: own mutex

void Watch(uint32_t a, uint32_t b)
{
    std::lock_guard<std::mutex> guard(s_notes.lock);
    s_notes.partner[a] = b;
    s_notes.partner[b] = a;
    s_notes.size.store(static_cast<uint32_t>(s_notes.partner.size()), std::memory_order_release);
}

void Unwatch(uint32_t a, uint32_t b)
{
    std::lock_guard<std::mutex> guard(s_notes.lock);
    s_notes.partner.erase(a);
    s_notes.partner.erase(b);
    s_notes.size.store(static_cast<uint32_t>(s_notes.partner.size()), std::memory_order_release);
}

// Takes the pair's notes out; the last one counts.
std::optional<EndNote> TakeEnd(uint32_t a, uint32_t b)
{
    std::lock_guard<std::mutex> guard(s_notes.lock);
    std::optional<EndNote> found;
    for (auto it = s_notes.ends.begin(); it != s_notes.ends.end();)
    {
        if ((it->winner == a && it->loser == b) || (it->winner == b && it->loser == a))
        {
            found = *it;
            it = s_notes.ends.erase(it);
        }
        else
            ++it;
    }
    return found;
}

std::string ReadSetting(std::vector<std::pair<std::string, std::string>> const& entries, char const* name, char const* fallback)
{
    std::string value;
    for (auto const& entry : entries)
        if (entry.first == name)
            value = entry.second;
    return value.empty() ? sConfig.GetStringDefault(name, fallback) : value;
}

::Player* FindBot(uint32_t guid)
{
    return sObjectAccessor.FindPlayer(ObjectGuid(HIGHGUID_PLAYER, guid));
}

// Takes off what the partner's pet left on it in the duel; how many. By caster too: another's same spell stays.
uint32_t DropPetDebuffs(::Player* player, ObjectGuid partner, std::time_t duelStart)
{
    std::vector<std::pair<uint32, ObjectGuid>> found;
    for (auto const& entry : player->GetSpellAuraHolderMap())
    {
        SpellAuraHolder* const holder = entry.second;
        Debuff d;
        d.positive = holder->IsPositive();
        d.byPet = holder->GetCasterGuid().IsPet();
        d.applied = holder->GetAuraApplyTime();
        if (!IsDuelPetDebuff(d, duelStart))
            continue;
        ::Unit* const pet = holder->GetCaster();
        d.othersPet = pet && pet->GetOwnerGuid() != partner;
        if (IsDuelPetDebuff(d, duelStart))
            found.emplace_back(holder->GetId(), holder->GetCasterGuid());
    }
    for (auto const& debuff : found)
        player->RemoveAurasByCasterSpell(debuff.first, debuff.second);
    return static_cast<uint32_t>(found.size());
}

ai::TravelTarget* TargetOf(::PlayerbotAI* ai)
{
    return ai && ai->GetAiObjectContext() ? ai->GetAiObjectContext()->GetValue<ai::TravelTarget*>("travel target")->Get() : nullptr;
}

void ForgetTripFlags(::PlayerbotAI* ai)
{
    ai->GetAiObjectContext()->GetValue<bool>("travel target active")->Reset();
    ai->GetAiObjectContext()->GetValue<bool>("travel target traveling")->Reset();
}

// What the bot's old trip leaves behind when another target takes its place; the walk would still act on it.
void DropOldTrip(::PlayerbotAI* ai, ai::TravelTarget* target)
{
    // A condition that turns false, or a group member now in another group, ends the walk.
    target->SetConditions({});
    target->SetGroupCopy(ai::GuidPosition());
    // A flight plan sends it to the flight master, and a service purpose stops it up to 10 yd short of the point.
    ai::AiObjectContext* const context = ai->GetAiObjectContext();
    context->GetValue<int32>("manual int", "flight from node")->Set(0);
    context->GetValue<int32>("manual int", "flight to node")->Set(0);
    context->GetValue<std::string>("manual string", "future travel purpose")->Reset();
}

// Is the bot's travel target still our walk to point?
bool TripIsOurs(ai::TravelTarget* target, TestAnchor::Spot const& point)
{
    if (!target || !target->IsForced())
        return false;
    auto* const temp = dynamic_cast<ai::TemporaryTravelDestination*>(target->GetDestination());
    ai::WorldPosition const* const p = temp ? temp->getPosition() : nullptr;
    return p && p->getMapId() == point.map && p->getX() == point.x && p->getY() == point.y;
}

void EndTrip(::PlayerbotAI* ai, TestAnchor::Spot const& point)
{
    ai::TravelTarget* const target = TargetOf(ai);
    if (!TripIsOurs(target, point))
        return;
    MaNGOS::Singleton<ai::TravelMgr>::Instance().SetNullTravelTarget(target);
    target->SetForced(false);
    target->SetConditions({});
    ForgetTripFlags(ai);
}

// "travel once" keeps a bot fully active, near a player or not.
void KeepActive(::PlayerbotAI* ai, bool& added)
{
    if (ai->HasStrategy("travel once", BotState::BOT_STATE_NON_COMBAT))
        return;
    ai->ChangeStrategy("+travel once", BotState::BOT_STATE_NON_COMBAT);
    added = true;
}

void Wake(::PlayerbotAI* ai)
{
    ai->ClearActionClock();
    ai->RequestTurnWake();
}

float YardsTo(::Player const* bot, TestAnchor::Spot const& spot)
{
    return Distance2d(bot->GetPositionX(), bot->GetPositionY(), spot.x, spot.y);
}

bool DuelsAllowedAt(::Player* bot)
{
    auto const* const area = AreaEntry::GetById(bot->GetAreaId());
    return area && (area->Flags & AREA_FLAG_DUEL);
}

// Asked, counting down or fighting: the core's duel between the two is open.
bool InDuel(::Player const* bot, uint32_t partner)
{
    return bot->m_duel && !bot->m_duel->finished && bot->m_duel->opponent.GetCounter() == partner;
}

// The other one has said yes: the countdown runs, or the fight. Also of a duel that is just ending.
bool Accepted(::Player const* bot)
{
    return bot->m_duel && (bot->m_duel->startTimer || bot->m_duel->startTime);
}

bool TakenByOthers(::Player* bot)
{
    return HireLifecycle::Instance().IsHired(bot->GetObjectGuid()) || sRandomBotFacade.IsPinnedBot(bot->GetGUIDLow()) ||
        RunReleaseHold::HeldByRun(bot) || BotCommands::KeepsRunGroup(bot);
}

Facts FactsOf(::Player* bot, ::PlayerbotAI* ai)
{
    Facts f;
    uint32_t const guid = bot->GetGUIDLow();
    ::Map* const map = bot->FindMap();
    f.present = map && !map->Instanceable() && bot->IsAlive() && !bot->IsBeingTeleported() && !bot->IsTaxiFlying() &&
        !bot->GetTransport() && !BotManager::Instance().IsFarParked(guid);
    if (!f.present)
        return f;
    f.fighting = sServerFacade.IsInCombat(bot);
    f.grouped = bot->GetGroup() || bot->GetGroupInvite();
    f.owned = bot->InBattleGroundQueue() || !BotActivityLeaseManager::Instance().IsAvailableForBackground(guid) ||
        TakenByOthers(bot) || DowntimeService::IsDowntimeActive(ai);
    if (f.fighting || f.grouped || f.owned)
        return f;
    ai::TravelTarget* const target = TargetOf(ai);
    Trip trip;
    trip.found = target != nullptr;
    if (target)
    {
        trip.forced = target->IsForced();
        trip.choosing = target->GetStatus() == ai::TravelStatus::TRAVEL_STATUS_PREPARE;
        trip.conditions = target->GetConditions();
    }
    f.trip = SkipOfTrip(trip);
    f.duels = !bot->m_duel && !bot->IsHardcore() && ai->HasStrategy("duel", BotState::BOT_STATE_NON_COMBAT) &&
        ai->HasStrategy("travel", BotState::BOT_STATE_NON_COMBAT);
    f.standing = bot->GetStandState() == UNIT_STAND_STATE_STAND;
    f.level = bot->GetLevel();
    f.healthPct = bot->GetHealthPercent();
    return f;
}

State StateOf(::Player* bot, uint32_t guid)
{
    State s;
    s.found = bot != nullptr;
    if (!bot)
        return s;
    s.alive = bot->IsAlive();
    s.moving = bot->IsBeingTeleported() || bot->IsTaxiFlying();
    s.claimed = BotActivityLeaseManager::Instance().GetActivity(guid) != BotActivity::Duel || TakenByOthers(bot);
    s.grouped = bot->GetGroup() || bot->GetGroupInvite();
    s.combat = sServerFacade.IsInCombat(bot);
    return s;
}

// A real player who can see it, or a test anchor.
bool PlayerNear(Place const& place, uint32_t yards)
{
    for (uint32_t i = 0; i < TestAnchor::Count(); ++i)
    {
        TestAnchor::Spot const& at = TestAnchor::Get(i);
        if (at.on && at.map == place.spot.map && Distance2d(at.x, at.y, place.spot.x, place.spot.y) <= yards)
            return true;
    }
    for (auto const& entry : sWorld.GetAllSessions())
    {
        ::WorldSession* const session = entry.second;
        ::Player* const player = session && session->HasNetworkTransport() ? session->GetPlayer() : nullptr;
        if (player && player->IsInWorld() && player->GetMapId() == place.spot.map && YardsTo(player, place.spot) <= yards &&
            !BotManager::Instance().IsBot(player->GetObjectGuid()))
            return true;
    }
    return false;
}

// The line for the server log, and a TownDuel row in bot_events.csv.
void Say(std::string const& line, ::Player* bot, char const* what, uint32_t id, std::string const& spot, std::string const& detail)
{
    TB_LOG_BASIC("%s", line.c_str());
    ::PlayerbotAI* const ai = bot ? PlayerbotAIStorage::Instance().GetAI(bot) : nullptr;
    if (ai && sPlayerbotAIConfig.hasLog("bot_events.csv"))
        sPlayerbotAIConfig.logEvent(ai, "TownDuel", std::string(what), std::to_string(id), spot, detail);
}

} // namespace

TownDuelService& TownDuelService::Instance()
{
    static TownDuelService instance; // T4: world-thread
    return instance;
}

bool TownDuelService::Watching()
{
    return s_notes.size.load(std::memory_order_acquire) != 0;
}

void TownDuelService::NoteDuelEnd(::Player* winner, ::Player* loser, uint32_t type)
{
    EndNote note{ winner->GetGUIDLow(), loser->GetGUIDLow(), type };
    {
        std::lock_guard<std::mutex> guard(s_notes.lock);
        auto const it = s_notes.partner.find(note.winner);
        if (it == s_notes.partner.end() || it->second != note.loser)
            return;
    }
    // Here and not only in Update: the core's 2 s without damage begin now, and one slow tick could outlast them.
    // On two maps the other one is another thread's; Update looks at both again.
    note.duelStart = loser->m_duel ? loser->m_duel->startTime : 0;
    note.accepted = Accepted(loser);
    if (winner->IsInWorld() && loser->IsInWorld() && winner->GetMap() == loser->GetMap())
        note.petDebuffs = DropPetDebuffs(winner, loser->GetObjectGuid(), note.duelStart) +
            DropPetDebuffs(loser, winner->GetObjectGuid(), note.duelStart);
    std::lock_guard<std::mutex> guard(s_notes.lock);
    s_notes.ends.push_back(note);
}

void TownDuelService::NoteDeath(uint32_t victim, uint32_t killerPlayer, bool killerIsCreature, std::string const& killerName)
{
    std::lock_guard<std::mutex> guard(s_notes.lock);
    auto const it = s_notes.partner.find(victim);
    if (it == s_notes.partner.end())
        return;
    Killer const killer = killerPlayer == victim ? Killer::Self : killerPlayer && killerPlayer == it->second ? Killer::Partner :
        killerPlayer ? Killer::Player : killerIsCreature ? Killer::Creature : Killer::None;
    s_notes.deaths.push_back({ victim, killer, killerName });
}

void TownDuelService::ReadSwitches(uint32_t nowMs)
{
    if (m_read && WorldTimer::getMSTimeDiff(m_readMs, nowMs) < 10 * 1000)
        return;
    m_readMs = nowMs;
    auto const entries = sPlayerbotAIConfig.FindConfigEntries("TownDuel");
    Settings const asked = ReadSettings(ReadSetting(entries, "AiPlayerbot.TownDuels", "0"),
        ReadSetting(entries, "AiPlayerbot.TownDuelEverySeconds", ""), ReadSetting(entries, "AiPlayerbot.TownDuelMaxPairs", ""),
        ReadSetting(entries, "AiPlayerbot.TownDuelPlayerYards", ""), ReadSetting(entries, "AiPlayerbot.TownDuelPickYards", ""));
    std::string const spots = ReadSetting(entries, "AiPlayerbot.TownDuelSpots", kDefaultSpots);
    bool const spotsNew = !m_read || spots != m_spotsText;
    bool const changed = spotsNew || asked.on != m_settings.on || asked.everySec != m_settings.everySec ||
        asked.maxPairs != m_settings.maxPairs || asked.playerYards != m_settings.playerYards || asked.pickYards != m_settings.pickYards;
    if (spotsNew)
    {
        PlaceList list = ParsePlaces(spots);
        m_spotsText = spots;
        m_places = std::move(list.entries);
        if (!list.error.empty())
            TB_LOG_BASIC("TortoiseBots: AiPlayerbot.TownDuelSpots not used (%s): no duels start", list.error.c_str());
    }
    if (spotsNew || asked.everySec != m_settings.everySec)
        m_clocks.clear(); // the new pause counts from the next duel on, not after the old one
    m_read = true;
    m_settings = asked;
    if (changed)
        TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.TownDuels: %d (every %u s, at most %u at a spot, player within "
            "%u yd, bots from %u yd, %u spots)", asked.on ? 1 : 0, asked.everySec, asked.maxPairs, asked.playerYards,
            asked.pickYards, static_cast<uint32_t>(m_places.size()));
}

void TownDuelService::PauseSpot(std::string const& name, uint32_t nowMs)
{
    SpotClock& clock = m_clocks[name];
    clock.dueMs = nowMs + PauseMs(m_settings.everySec, frand(0.0f, 1.0f));
    clock.set = true;
}

uint32_t TownDuelService::OpenAt(std::string const& name, uint32_t exceptId) const
{
    uint32_t open = 0;
    for (Pair const& pair : m_pairs)
        open += pair.id != exceptId && pair.place.name == name && pair.phase != Phase::After;
    return open;
}

void TownDuelService::Update(uint32_t diff)
{
    m_sinceMs += diff;
    if (m_sinceMs < 1000)
        return;
    m_sinceMs = 0;
    uint32_t const nowMs = WorldTimer::getMSTime();
    ReadSwitches(nowMs);
    if (!m_settings.on && m_pairs.empty())
        return;

    LogDeaths();
    for (size_t i = 0; i < m_pairs.size();)
    {
        if (Step(m_pairs[i], nowMs))
            ++i;
        else
            m_pairs.erase(m_pairs.begin() + static_cast<std::ptrdiff_t>(i));
    }
    if (!m_settings.on)
        return;
    for (Place const& place : m_places)
    {
        SpotClock const& clock = m_clocks[place.name];
        if (clock.set && static_cast<int32_t>(nowMs - clock.dueMs) < 0)
            continue;
        if (OpenAt(place.name, 0) < m_settings.maxPairs && PlayerNear(place, m_settings.playerYards))
            TryStart(place, nowMs);
    }
}

void TownDuelService::LogDeaths()
{
    std::vector<DeathNote> deaths;
    {
        std::lock_guard<std::mutex> guard(s_notes.lock);
        deaths.swap(s_notes.deaths);
    }
    for (DeathNote const& death : deaths)
        for (Pair const& pair : m_pairs)
            for (Bot const& bot : pair.bot)
                if (bot.guid == death.victim)
                    Say(DeathLine(pair.id, pair.place.name, bot.name, pair.phase, death.killer, death.name), FindBot(bot.guid),
                        "death", pair.id, pair.place.name, std::string(KillerName(death.killer)) + " " + PhaseName(pair.phase));
}

void TownDuelService::TryStart(Place const& place, uint32_t nowMs)
{
    uint32_t skipped[static_cast<size_t>(Skip::Count)] = {};
    std::vector<Candidate> free;
    for (::Player* const bot : BotManager::Instance().GetAllBots())
    {
        if (!bot || !bot->IsInWorld() || bot->GetMapId() != place.spot.map || YardsTo(bot, place.spot) > m_settings.pickYards ||
            !BotManager::Instance().IsRandomBot(bot->GetObjectGuid()))
            continue;
        ::PlayerbotAI* const ai = PlayerbotAIStorage::Instance().GetAI(bot);
        if (!ai)
            continue;
        Facts facts = FactsOf(bot, ai);
        for (Pair const& pair : m_pairs)
            for (Bot const& used : pair.bot)
                facts.rested = facts.rested && used.guid != bot->GetGUIDLow();
        Skip const skip = SkipOf(facts, sPlayerbotAIConfig.botAcceptDuelMinimumLevel);
        ++skipped[static_cast<size_t>(skip)];
        if (skip == Skip::None)
            free.push_back({ bot->GetGUIDLow(), facts.level, static_cast<uint32_t>(bot->GetTeam()), YardsTo(bot, place.spot) });
    }

    Candidate chosen[2];
    bool const found = ChoosePair(free, urand(0, 1000000), chosen[0], chosen[1]);
    ::Player* const players[2] = { found ? FindBot(chosen[0].guid) : nullptr, found ? FindBot(chosen[1].guid) : nullptr };
    if (!players[0] || !players[1])
    {
        SpotClock& clock = m_clocks[place.name];
        clock.dueMs = nowMs + kRetryMs;
        clock.set = true;
        if (!clock.said || WorldTimer::getMSTimeDiff(clock.saidMs, nowMs) >= kNoPairLogMs)
        {
            clock.said = true;
            clock.saidMs = nowMs;
            TB_LOG_BASIC("%s", NoPairLine(place.name, skipped).c_str());
        }
        return;
    }

    PauseSpot(place.name, nowMs);
    Pair pair;
    pair.id = m_nextId++;
    pair.place = place;
    pair.phaseMs = nowMs;
    pair.asker = static_cast<int>(urand(0, 1));
    float const turn = frand(0.0f, 1.0f);
    for (int i = 0; i < 2; ++i)
    {
        pair.bot[i].guid = chosen[i].guid;
        pair.bot[i].name = players[i]->GetName();
        pair.bot[i].point = StandPoint(place.spot, turn, i);
    }
    Watch(chosen[0].guid, chosen[1].guid);
    Say(PickedLine(pair.id, place.name, pair.bot[0].name, chosen[0].level, pair.bot[1].name, chosen[1].level,
        static_cast<uint32_t>(chosen[0].yards), static_cast<uint32_t>(chosen[1].yards)), players[0], "picked", pair.id,
        place.name, pair.bot[1].name);
    for (int i = 0; i < 2; ++i)
        if (!Send(pair.bot[i], players[i], nowMs))
        {
            CallOff(pair, Cancel::Claimed, pair.bot[i].name, nowMs);
            return;
        }
    m_pairs.push_back(std::move(pair));
}

// The walk: a forced trip like the director's and GoAction's, so the bot goes there the way it goes anywhere. It replaces
// the bot's own trip, which is not put back: the bot chooses anew after the duel.
bool TownDuelService::Send(Bot& bot, ::Player* player, uint32_t nowMs)
{
    ::PlayerbotAI* const ai = PlayerbotAIStorage::Instance().GetAI(player);
    ai::TravelTarget* const target = TargetOf(ai);
    if (!target || !BotActivityLeaseManager::Instance().TryAcquire(bot.guid, BotActivity::Duel, kLeaseMs))
        return false;
    auto* const destination = new ai::TemporaryTravelDestination(ai::WorldPosition(bot.point.map, bot.point.x, bot.point.y, bot.point.z));
    target->SetTarget(destination, destination->getPosition()); // owns it from here
    target->SetForced(true);
    DropOldTrip(ai, target);
    ForgetTripFlags(ai);
    bot.trip = true;
    KeepActive(ai, bot.travelOnce);
    // True: the owner before us had added "travel once"; taking it back is ours now.
    if (Overrides::Service::Instance().Register(bot.guid, player->GetName(), Overrides::Owner::Go, kReason, nowMs, kLeaseMs,
        false, bot.travelOnce))
        bot.travelOnce = true;
    Wake(ai);
    return true;
}

// Takes back what this service left on the bot, and only that.
void TownDuelService::LetGo(Bot& bot, uint32_t nowMs)
{
    Overrides::Record record;
    bool const recorded = Overrides::Service::Instance().Find(bot.guid, record);
    bool const recordOurs = recorded && record.owner == Overrides::Owner::Go && std::string(record.reason) == kReason;
    ::Player* const player = FindBot(bot.guid);
    ::PlayerbotAI* const ai = player ? PlayerbotAIStorage::Instance().GetAI(player) : nullptr;
    if (ai)
    {
        if (bot.trip)
            EndTrip(ai, bot.point);
        // An owner since then that wants "travel once" keeps it and takes it back itself.
        if (bot.travelOnce && !(recorded && !recordOurs && record.travelOnce) &&
            ai->HasStrategy("travel once", BotState::BOT_STATE_NON_COMBAT))
            ai->ChangeStrategy("-travel once", BotState::BOT_STATE_NON_COMBAT);
        if (BotActivityLeaseManager::Instance().GetActivity(bot.guid) == BotActivity::Duel)
            Wake(ai);
        bot.endX = player->GetPositionX();
        bot.endY = player->GetPositionY();
    }
    if (recordOurs)
        Overrides::Service::Instance().Release(bot.guid, Overrides::Owner::Go, Overrides::How::Exit, nowMs);
    bot.trip = bot.travelOnce = false;
    BotActivityLeaseManager::Instance().Release(bot.guid, BotActivity::Duel); // another's lease stays
}

// Both back to their own lives. A pair that fought is kept (Phase::After) for its last line and as "rested".
bool TownDuelService::Finish(Pair& pair, uint32_t nowMs)
{
    for (Bot& bot : pair.bot)
        LetGo(bot, nowMs);
    TakeEnd(pair.bot[0].guid, pair.bot[1].guid); // of our own DuelComplete
    if (!OpenAt(pair.place.name, pair.id))
        PauseSpot(pair.place.name, nowMs); // the pause is from the end of one to the next
    if (pair.phase != Phase::Fight)
    {
        Unwatch(pair.bot[0].guid, pair.bot[1].guid);
        return false;
    }
    pair.phase = Phase::After;
    pair.phaseMs = nowMs;
    pair.sweep = true;
    return true;
}

bool TownDuelService::CallOff(Pair& pair, Cancel reason, std::string const& who, uint32_t nowMs)
{
    ::Player* const players[2] = { FindBot(pair.bot[0].guid), FindBot(pair.bot[1].guid) };
    for (int i = 0; i < 2; ++i)
        if (players[i] && InDuel(players[i], pair.bot[1 - i].guid))
        {
            pair.accepted = pair.accepted || Accepted(players[i]);
            players[i]->DuelComplete(DUEL_INTERRUPTED); // ends it for both
        }
    if (std::optional<EndNote> const end = TakeEnd(pair.bot[0].guid, pair.bot[1].guid)) // of that
    {
        pair.petDebuffs += end->petDebuffs;
        pair.accepted = pair.accepted || end->accepted;
    }
    if (pair.phase == Phase::Fight)
    {
        for (::Player* const player : players)
            if (player && player->IsInWorld())
                player->CombatStopWithPets(true);
        Sweep(pair, players);
    }
    Say(CancelledLine(pair.id, pair.place.name, pair.bot[0].name, pair.bot[1].name, reason, who, pair.phase,
        WorldTimer::getMSTimeDiff(pair.phaseMs, nowMs) / 1000, pair.accepted), players[0] ? players[0] : players[1], "cancelled", pair.id,
        pair.place.name, std::string(CancelName(reason)) + " " + PhaseName(pair.phase));
    SayDebuffs(pair, players);
    return Finish(pair, nowMs);
}

void TownDuelService::Started(Pair& pair, ::Player* const (&players)[2], uint32_t nowMs)
{
    std::string const& by = pair.bot[pair.asker].name;
    std::string const& to = pair.bot[1 - pair.asker].name;
    Say(StartedLine(pair.id, pair.place.name, by, to, WorldTimer::getMSTimeDiff(pair.phaseMs, nowMs) / 1000),
        players[pair.asker], "started", pair.id, pair.place.name, to);
    if (::Player* const asker = players[pair.asker]; asker && InDuel(asker, pair.bot[1 - pair.asker].guid) && asker->m_duel->startTime)
        pair.duelStart = asker->m_duel->startTime; // else the end's note has brought it
    pair.accepted = true;
    pair.phase = Phase::Fight;
    pair.phaseMs = nowMs;
}

bool TownDuelService::Ended(Pair& pair, ::Player* const (&players)[2], uint32_t winner, bool fled, uint32_t nowMs)
{
    int const won = winner == pair.bot[0].guid ? 0 : 1;
    uint32_t const seconds = WorldTimer::getMSTimeDiff(pair.phaseMs, nowMs) / 1000;
    if (fled) // the core stops the fight itself when one is beaten
        for (::Player* const player : players)
            if (player && player->IsInWorld())
                player->CombatStopWithPets(true);
    Sweep(pair, players);
    Say(EndedLine(pair.id, pair.place.name, pair.bot[won].name, pair.bot[1 - won].name, fled, seconds, pair.petDebuffs),
        players[won], "ended", pair.id, pair.place.name, std::to_string(seconds));
    pair.petDebuffs = 0;
    return Finish(pair, nowMs);
}

void TownDuelService::Sweep(Pair& pair, ::Player* const (&players)[2])
{
    for (int i = 0; i < 2; ++i)
        if (players[i] && players[i]->IsInWorld())
            pair.petDebuffs += DropPetDebuffs(players[i], ObjectGuid(HIGHGUID_PLAYER, pair.bot[1 - i].guid), pair.duelStart);
}

void TownDuelService::SayDebuffs(Pair& pair, ::Player* const (&players)[2])
{
    if (!pair.petDebuffs)
        return;
    Say(DebuffsLine(pair.id, pair.place.name, pair.petDebuffs), players[0] ? players[0] : players[1], "debuffs", pair.id,
        pair.place.name, std::to_string(pair.petDebuffs));
    pair.petDebuffs = 0;
}

void TownDuelService::LogAfter(Pair const& pair, ::Player* const (&players)[2])
{
    for (int i = 0; i < 2; ++i)
    {
        Bot const& bot = pair.bot[i];
        AfterFacts f;
        if (::Player* const player = players[i])
        {
            ai::TravelTarget* const target = TargetOf(PlayerbotAIStorage::Instance().GetAI(player));
            f.found = true;
            f.alive = player->IsAlive();
            f.goal = target && target->IsActive();
            f.combat = sServerFacade.IsInCombat(player);
            f.duel = InDuel(player, pair.bot[1 - i].guid);
            f.movedYards = static_cast<uint32_t>(Distance2d(player->GetPositionX(), player->GetPositionY(), bot.endX, bot.endY));
            f.healthPct = static_cast<uint32_t>(player->GetHealthPercent());
        }
        Say(AfterLine(pair.id, pair.place.name, bot.name, f), players[i], "after", pair.id, pair.place.name, bot.name);
    }
}

bool TownDuelService::Step(Pair& pair, uint32_t nowMs)
{
    ::Player* const players[2] = { FindBot(pair.bot[0].guid), FindBot(pair.bot[1].guid) };
    uint32_t const inPhaseMs = WorldTimer::getMSTimeDiff(pair.phaseMs, nowMs);
    if (pair.phase == Phase::After)
    {
        if (pair.sweep) // at least once, however long the tick was
        {
            Sweep(pair, players);
            SayDebuffs(pair, players);
            pair.sweep = inPhaseMs < kSweepMs;
        }
        if (inPhaseMs < kAfterMs)
            return true;
        LogAfter(pair, players);
        Unwatch(pair.bot[0].guid, pair.bot[1].guid);
        TakeEnd(pair.bot[0].guid, pair.bot[1].guid);
        return false;
    }

    std::optional<EndNote> const end = TakeEnd(pair.bot[0].guid, pair.bot[1].guid);
    if (end)
    {
        if (end->duelStart)
            pair.duelStart = end->duelStart;
        pair.petDebuffs += end->petDebuffs;
        pair.accepted = pair.accepted || end->accepted;
    }
    // Beaten is beaten, whatever has happened to either since. It may have started and ended between two looks.
    if (end && end->type == DUEL_WON)
    {
        if (pair.phase == Phase::Asked)
            Started(pair, players, nowMs);
        return Ended(pair, players, end->winner, false, nowMs);
    }
    // Before the look for reasons to call it off: from here on the two are in combat, with each other.
    if (pair.phase == Phase::Asked && players[0] && players[1] && InDuel(players[pair.asker], pair.bot[1 - pair.asker].guid) &&
        players[pair.asker]->m_duel->startTime)
    {
        Started(pair, players, nowMs);
        for (int i = 0; i < 2; ++i)
            if (::PlayerbotAI* const ai = PlayerbotAIStorage::Instance().GetAI(players[i]))
            {
                KeepActive(ai, pair.bot[i].travelOnce); // accepting has reset the strategies
                Wake(ai);
            }
    }
    bool const fled = end && end->type == DUEL_FLED && pair.phase == Phase::Fight;
    if (!m_settings.on && !fled)
        return CallOff(pair, Cancel::SwitchedOff, "", nowMs);
    for (int i = 0; i < 2; ++i)
    {
        // A logout or a teleport ends a duel as "fled" too; those are called off by their own name.
        Cancel const cancel = CancelOf(StateOf(players[i], pair.bot[i].guid), pair.phase == Phase::Fight);
        if (cancel != Cancel::None && !(fled && (cancel == Cancel::Claimed || cancel == Cancel::Grouped)))
            return CallOff(pair, cancel, pair.bot[i].name, nowMs);
    }
    if (pair.phase == Phase::Walk)
        return StepWalk(pair, players, nowMs);

    std::string const& other = pair.bot[1 - pair.asker].name;
    bool const open = InDuel(players[pair.asker], pair.bot[1 - pair.asker].guid);
    if (pair.phase == Phase::Asked)
    {
        if (end || !open)
            return CallOff(pair, Cancel::Declined, other, nowMs);
        if (inPhaseMs >= kMaxAskMs)
            return CallOff(pair, Cancel::NotAccepted, other, nowMs);
        if (players[pair.asker]->m_duel->startTimer && inPhaseMs >= kAnswerMs) // the countdown: both stay put
            for (::Player* const player : players)
                if (::PlayerbotAI* const ai = PlayerbotAIStorage::Instance().GetAI(player))
                {
                    player->StopMoving();
                    ai->SetActionDuration(kHoldMs);
                }
        return true;
    }

    // Phase::Fight
    if (fled)
        return Ended(pair, players, end->winner, true, nowMs);
    if (end || !open)
        return CallOff(pair, Cancel::Interrupted, "", nowMs);
    if (WorldTimer::getMSTimeDiff(pair.phaseMs, nowMs) >= kMaxFightMs)
        return CallOff(pair, Cancel::TooLong, "", nowMs);
    return true;
}

bool TownDuelService::StepWalk(Pair& pair, ::Player* const (&players)[2], uint32_t nowMs)
{
    for (int i = 0; i < 2; ++i)
    {
        Bot& bot = pair.bot[i];
        ::Player* const player = players[i];
        ::PlayerbotAI* const ai = PlayerbotAIStorage::Instance().GetAI(player);
        if (!ai)
            return CallOff(pair, Cancel::Offline, bot.name, nowMs);
        if (player->m_duel)
            return CallOff(pair, Cancel::OtherDuel, bot.name, nowMs);
        if (!bot.placing)
        {
            if (player->GetMapId() != bot.point.map || YardsTo(player, bot.point) > kArriveYards)
            {
                if (!TripIsOurs(TargetOf(ai), bot.point))
                    return CallOff(pair, Cancel::TripLost, bot.name, nowMs);
                continue;
            }
            // There. The trip ends here (the travel code never sees a temporary one arrive); the last steps go to its
            // own side of the spot, with its turns held.
            EndTrip(ai, bot.point);
            Overrides::Service::Instance().Release(bot.guid, Overrides::Owner::Go, Overrides::How::Exit, nowMs);
            bot.trip = false;
            ai->Unmount();
            player->GetMotionMaster()->MovePoint(0, bot.point.x, bot.point.y, bot.point.z, MOVE_PATHFINDING | MOVE_RUN_MODE);
            bot.placing = true;
            bot.placeMs = nowMs;
        }
        ai->SetActionDuration(kHoldMs);
        if (!bot.placed && (YardsTo(player, bot.point) <= kPlacedYards || WorldTimer::getMSTimeDiff(bot.placeMs, nowMs) >= kPlaceMs))
        {
            bot.placed = true;
            player->StopMoving();
        }
    }
    if (pair.bot[0].placed && pair.bot[1].placed)
        return Ask(pair, players, nowMs);
    if (WorldTimer::getMSTimeDiff(pair.phaseMs, nowMs) >= kMaxWalkMs + kPlaceMs)
        return CallOff(pair, Cancel::WalkTimeout, pair.bot[pair.bot[0].placed ? 1 : 0].name, nowMs);
    return true;
}

// One asks the other as a player would: the Duel spell plants the flag and sends both the request. The other bot's
// "accept duel" answers it in its own turn; the asker gets the same message, and the core ignores its accept.
bool TownDuelService::Ask(Pair& pair, ::Player* const (&players)[2], uint32_t nowMs)
{
    for (int i = 0; i < 2; ++i)
    {
        if (players[i]->GetHealthPercent() < kMinHealthPct)
            return CallOff(pair, Cancel::LowHealth, pair.bot[i].name, nowMs);
        if (!DuelsAllowedAt(players[i]))
            return CallOff(pair, Cancel::NoDuelArea, pair.bot[i].name, nowMs);
    }
    ::Player* const asker = players[pair.asker];
    ::Player* const other = players[1 - pair.asker];
    asker->SetStandState(UNIT_STAND_STATE_STAND);
    other->SetStandState(UNIT_STAND_STATE_STAND);
    asker->SetFacingToObject(other);
    other->SetFacingToObject(asker);
    asker->CastSpell(other, kDuelSpell, true);
    if (!InDuel(asker, other->GetGUIDLow()))
        return CallOff(pair, Cancel::Refused, pair.bot[1 - pair.asker].name, nowMs);
    Say(AskedLine(pair.id, pair.place.name, asker->GetName(), other->GetName(),
        WorldTimer::getMSTimeDiff(pair.phaseMs, nowMs) / 1000), asker, "asked", pair.id, pair.place.name, other->GetName());
    pair.phase = Phase::Asked;
    pair.phaseMs = nowMs;
    for (::Player* const player : players)
        if (::PlayerbotAI* const ai = PlayerbotAIStorage::Instance().GetAI(player))
            Wake(ai);
    return true;
}

} // namespace TortoiseBots
