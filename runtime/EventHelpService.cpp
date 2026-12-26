// pi-lens-ignore-file: clang:pp_file_not_found,clang:unknown_typename,clang:use_of_undeclared_identifier,clang:unknown_type_name,clang:undeclared_var_use,clang:incomplete_member_access
#include "EventHelpService.h"

#include "BotActivityLease.h"
#include "BotManager.h"
#include "BotOverrides.h"
#include "DowntimeService.h"
#include "EventEnemies.h"
#include "GuildOrderPoolPolicy.h"
#include "GuildOrderStore.h"
#include "LftBotFillService.h"
#include "OpenGroupBots.h"
#include "OpenGroupQuery.h"
#include "policy/hire/LftRoleKitPolicy.h"

#include "../ai/playerbot/playerbot.h"
#include "../ai/playerbot/PlayerbotAI.h"
#include "../ai/playerbot/PlayerbotAIConfig.h"
#include "../ai/playerbot/RandomBotFacade.h"
#include "../ai/playerbot/ServerFacade.h"
#include "../ai/playerbot/TravelMgr.h"
#include "../ai/playerbot/WorldPosition.h"
#include "../ai/playerbot/strategy/values/TravelValues.h"
#include "../commands/BotCommandContext.h"
#include "../host/ModuleLog.h"
#include "ServiceTrip.h"

#include "Player.h"
#include "World.h"

// An older core does not have it: then nobody can ask, and the service does nothing.
#if __has_include("WorldEventShared.h")
#ifndef WORLD_EVENT_RULES_ONLY
#define WORLD_EVENT_RULES_ONLY // the lists only, no server types
#define TORTOISE_EVENT_HELP_UNDEF
#endif
#include "WorldEventShared.h"
#ifdef TORTOISE_EVENT_HELP_UNDEF
#undef WORLD_EVENT_RULES_ONLY
#undef TORTOISE_EVENT_HELP_UNDEF
#endif
#endif

#include <algorithm>
#include <ctime>

namespace TortoiseBots
{

using namespace EventHelp;

namespace
{

// Free parked bots asked for their role in one look, in random order: there can be many hundred, and it reads the talents.
constexpr uint32_t kMaxParkedLooks = 60;
constexpr char const* kReason = "event-help";

#ifdef TORTOISE_WORLD_EVENT_SHARED
Point PointOf(WorldEventShared::Spot const& spot) { return { spot.x, spot.y, spot.z }; }

std::vector<Request> ReadRequests(std::time_t now)
{
    std::vector<Request> all;
    for (WorldEventShared::HelpRequest const& from : WorldEventShared::Help().Listen(now))
    {
        Request r;
        r.name = from.module + ":" + from.row;
        r.number = from.number;
        r.map = from.mapId;
        r.zone = from.zoneId;
        r.place = PointOf(from.place);
        r.gather = PointOf(from.gather);
        r.side = from.side == WorldEventShared::HelpSide::Horde ? Side::Horde : Side::Alliance;
        r.levelFrom = from.levelFrom;
        r.levelTo = from.levelTo;
        r.wanted = from.wanted;
        r.atLeast = from.atLeast;
        r.start = from.start;
        r.end = from.end;
        r.running = from.state == WorldEventShared::HelpState::Running;
        r.playerNear = from.playerNear;
        r.enemies.assign(from.enemies.begin(), from.enemies.end());
        all.push_back(std::move(r));
    }
    return all;
}

void SendAnswer(uint32_t number, uint32_t coming, uint32_t there)
{
    WorldEventShared::HelpAnswer answer;
    answer.coming = coming;
    answer.there = there;
    WorldEventShared::Help().Answer(number, answer);
}
#else
std::vector<Request> ReadRequests(std::time_t) { return {}; }
void SendAnswer(uint32_t, uint32_t, uint32_t) {}
#endif

float Yards(::Player const* bot, uint32_t map, Point const& p)
{
    return bot->GetMapId() == map ? static_cast<float>(bot->GetDistance3dToCenter(p.x, p.y, p.z)) : 1.0e9f;
}

bool OnGuildOrder(uint32_t guid)
{
    return GuildOrders::IsAvailable() && GuildOrders::KeepOrderBotOnline(GuildOrders::Find(guid));
}

// Stops at the first thing that rules the bot out (SkipOf asks in the same order), the dear ones last.
Facts AwakeFacts(::Player* bot, ::PlayerbotAI* ai, Request const& r, float limitYards)
{
    Facts f;
    uint32_t const guid = bot->GetGUIDLow();
    f.present = OpenGroup::Present(bot) && bot->IsAlive() && !bot->GetTransport();
    if (!f.present)
        return f;
    f.inZone = bot->GetMapId() == r.map && bot->GetCachedZoneId() == r.zone;
    f.yards = Yards(bot, r.map, r.gather);
    f.grouped = bot->GetGroup() || bot->GetGroupInvite();
    if (!f.inZone || f.yards > limitYards || f.grouped)
        return f;
    f.owned = !BotActivityLeaseManager::Instance().IsAvailableForBackground(guid) || OpenGroup::TakenByOthers(bot) ||
        bot->GetTradeData() || DowntimeService::IsDowntimeActive(ai);
    f.fighting = sServerFacade.IsInCombat(bot) || bot->m_duel;
    if (f.owned || f.fighting)
        return f;
    ai::TravelTarget* const target = ServiceTrip::TargetOf(ai);
    f.trip = !target || target->IsForced() || target->GetStatus() == ai::TravelStatus::TRAVEL_STATUS_PREPARE || OnGuildOrder(guid);
    f.travels = ai->HasStrategy("travel", BotState::BOT_STATE_NON_COMBAT);
    if (!f.trip && f.travels)
        f.errand = OpenGroup::NeedsErrand(ai);
    return f;
}

// A bot on paper is not in the world: only what can be read from the character itself.
Facts ParkedFacts(::Player* bot, ::PlayerbotAI* ai)
{
    Facts f;
    uint32_t const guid = bot->GetGUIDLow();
    f.parked = true;
    f.present = bot->IsAlive();
    f.grouped = bot->GetGroup() || bot->GetGroupInvite();
    f.owned = BotActivityLeaseManager::Instance().GetActivity(guid) != BotActivity::Parked || OpenGroup::TakenByOthers(bot);
    f.trip = OnGuildOrder(guid);
    f.travels = ai->HasStrategy("travel", BotState::BOT_STATE_NON_COMBAT);
    if (SkipOf(f, 0.0f) != Skip::None)
        return f;
    ai::AiObjectContext* const context = ai->GetAiObjectContext();
    f.errand = context->GetValue<uint8>("bag space")->Get() > 80 || context->GetValue<bool>("should repair")->Get();
    return f;
}

// Is the bot's trip still our walk?
bool IsWalking(ai::TravelTarget* target, Request const& r)
{
    auto* const temp = target && target->IsForced() ? dynamic_cast<ai::TemporaryTravelDestination*>(target->GetDestination()) : nullptr;
    ai::WorldPosition const* const p = temp ? temp->getPosition() : nullptr;
    return p && p->getMapId() == r.map && p->getX() == r.gather.x && p->getY() == r.gather.y;
}

} // namespace

EventHelpService& EventHelpService::Instance()
{
    static EventHelpService instance; // T4: world-thread
    return instance;
}

void EventHelpService::ReadSwitch(uint32_t nowMs)
{
    if (m_read && WorldTimer::getMSTimeDiff(m_readMs, nowMs) < 10 * 1000)
        return;
    m_readMs = nowMs;
    auto const entries = sPlayerbotAIConfig.FindConfigEntries("EventHelper");
    m_settings = ReadSettings([&entries](char const* name) { return ServiceTrip::ReadSetting(entries, name, ""); });
    std::string const text = SettingsText(m_settings);
    if (!m_read || text != m_settingsText)
        TB_LOG_BASIC("TortoiseBots: run switch %s", text.c_str());
    m_settingsText = text;
    m_read = true;
}

uint32_t EventHelpService::Used() const
{
    size_t used = 0;
    for (Crew const& crew : m_crews)
        used += crew.helpers.size();
    return static_cast<uint32_t>(used);
}

bool EventHelpService::IsHelper(uint32_t guid) const
{
    for (Crew const& crew : m_crews)
        for (Helper const& helper : crew.helpers)
            if (helper.guid == guid)
                return true;
    return false;
}

void EventHelpService::Update(uint32_t diff)
{
    m_sinceMs += diff;
    if (m_sinceMs < 1000)
        return;
    uint32_t const passedMs = m_sinceMs;
    m_sinceMs = 0;
    uint32_t const nowMs = WorldTimer::getMSTime();
    ReadSwitch(nowMs);
    std::time_t const now = std::time(nullptr);
    EventEnemies::Instance().DropOld(now);
    if (!m_settings.on && m_crews.empty())
        return;

    std::vector<Request> const requests = m_settings.on ? ReadRequests(now) : std::vector<Request>();
    for (size_t i = 0; i < m_crews.size();)
    {
        Crew& crew = m_crews[i];
        if (crew.ending != End::None)
        {
            if (Finish(crew, passedMs, nowMs))
                m_crews.erase(m_crews.begin() + static_cast<std::ptrdiff_t>(i));
            else
                ++i;
            continue;
        }
        auto const open = std::find_if(requests.begin(), requests.end(),
            [&crew](Request const& r) { return r.number == crew.request.number; });
        End const end = EndOf(m_settings.on, open == requests.end() ? nullptr : &*open, now);
        if (end == End::None)
        {
            crew.request = *open;
            ++i;
            continue;
        }
        for (Helper const& helper : crew.helpers) // the event can end in the second its boss dies
            if (::Player* const bot = crew.fought && helper.claimed ? OpenGroup::FindBot(helper.guid) : nullptr;
                bot && OpenGroup::Present(bot) && bot->GetMapId() == crew.request.map)
            {
                LookAtEnemies(crew, bot->FindMap(), nullptr);
                break;
            }
        TB_LOG_BASIC("TortoiseBots: event help ended %s end=%s coming=%u there=%u thereAtStart=%d dead=%u result=%s",
            RequestText(crew.request).c_str(), EndName(end), static_cast<uint32_t>(crew.helpers.size()), crew.there,
            crew.thereAtStart, crew.deaths, ResultName(ResultOf(crew.fought, crew.won)));
        crew.ending = end; // Finish parts them in the next round
        ++i;
    }
    for (Request const& r : requests)
    {
        if (!IsOpen(r, now) || !Wanted(r) || std::any_of(m_crews.begin(), m_crews.end(),
            [&r](Crew const& crew) { return crew.request.number == r.number; }))
            continue;
        TB_LOG_BASIC("TortoiseBots: event help asked %s startsInSec=%d", RequestText(r).c_str(), static_cast<int>(r.start - now));
        Crew crew;
        crew.request = r;
        m_crews.push_back(std::move(crew));
    }
    Bring(passedMs, nowMs);
    for (Crew& crew : m_crews)
    {
        KeepHelpers(crew, passedMs, nowMs);
        if (crew.ending != End::None)
            continue;
        crew.noLandMs -= std::min(crew.noLandMs, passedMs);
        crew.pickMs += passedMs;
        if (crew.helpers.size() < Wanted(crew.request) && (!crew.looked || crew.pickMs >= kPickMs))
        {
            crew.looked = true;
            crew.pickMs = 0;
            Look(crew, now);
        }
        bool inCombat = false;
        for (Helper const& helper : crew.helpers)
            if (::Player* const bot = helper.claimed && helper.arrived ? OpenGroup::FindBot(helper.guid) : nullptr)
                inCombat |= bot->IsInWorld() && sServerFacade.IsInCombat(bot);
        bool const fought = crew.fighting;
        crew.fighting = IsFighting(crew.fighting, MayFight(crew.request, EnemyHere(crew)), inCombat);
        for (Helper& helper : crew.helpers)
        {
            if (!helper.claimed || helper.leaves)
                continue;
            EventEnemies::Instance().Set(helper.guid, crew.request.number, crew.request.enemies, crew.fighting);
            if (fought && !crew.fighting)
                EndStrike(helper, OpenGroup::AiOf(OpenGroup::FindBot(helper.guid)));
            if (!crew.fighting || !helper.arrived) // in the fight only the late ones still walk there
                Move(crew, helper, now, nowMs);
        }
        Gather(crew, now);
        if (crew.fighting)
            Fight(crew, nowMs);
        crew.there = CountThere(crew);
        if (crew.request.running && crew.thereAtStart < 0)
            crew.thereAtStart = static_cast<int>(crew.there);
        SendAnswer(crew.request.number, static_cast<uint32_t>(crew.helpers.size()), crew.there);
    }
}

// Renews the claims and lets go of who is gone or taken.
void EventHelpService::KeepHelpers(Crew& crew, uint32_t passedMs, uint32_t nowMs)
{
    BotActivityLeaseManager& leases = BotActivityLeaseManager::Instance();
    for (size_t i = 0; i < crew.helpers.size();)
    {
        Helper& helper = crew.helpers[i];
        ::Player* const bot = OpenGroup::FindBot(helper.guid);
        bool const found = bot && bot->IsInWorld() && OpenGroup::AiOf(bot);
        // Something else brought it back, for a player near it: from now on it is claimed like one that was awake.
        if (helper.parked && found && !BotManager::Instance().IsFarParked(helper.guid) &&
            leases.IsAvailableForBackground(helper.guid) && Claim(helper))
            helper.parked = false;
        HelperFacts f;
        f.parked = helper.parked;
        f.found = found;
        helper.goneMs = found ? 0 : helper.goneMs + passedMs;
        f.goneMs = helper.goneMs;
        f.between = !found && OpenGroup::BetweenMaps(helper.guid);
        f.ours = helper.parked ?
            BotManager::Instance().IsFarParked(helper.guid) && leases.GetActivity(helper.guid) == BotActivity::Parked :
            leases.GetActivity(helper.guid) == BotActivity::OpenGroup && (!found || (!OpenGroup::TakenByOthers(bot) &&
                (!bot->GetGroup() || bot->GetGroup()->GetId() == crew.groupId)));
        f.landMs = helper.landMs;
        bool const dead = found && !bot->IsAlive();
        if (dead && !helper.dead)
        {
            ++helper.deaths;
            ++crew.deaths;
            EndWalk(helper, OpenGroup::AiOf(bot), nowMs); // alive again it sets out anew
            helper.arrived = helper.held = false;
        }
        helper.dead = dead;
        f.gaveUp = dead && !MayRunBack(crew.request, std::time(nullptr));
        // The place moves with a boss that walks.
        helper.farMs = !found ? 0 : FarMs(helper.farMs, passedMs, helper.arrived,
            std::min(Yards(bot, crew.request.map, crew.request.gather), Yards(bot, crew.request.map, crew.request.place)),
            bot->IsAlive() && !sServerFacade.IsInCombat(bot));
        f.farMs = helper.farMs;
        Lost const lost = LostOf(f);
        helper.leaves = lost != Lost::None && WaitsForMate(crew, i);
        if (lost == Lost::None || helper.leaves)
        {
            if (!helper.parked)
                Claim(helper); // renews it
            ++i;
            continue;
        }
        if (lost == Lost::NoLanding)
            crew.noLandMs = kNoLandMs;
        LetGo(crew, helper, LostName(lost), nowMs);
        crew.helpers.erase(crew.helpers.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

bool EventHelpService::WaitsForMate(Crew const& crew, size_t self)
{
    ::Player* const bot = OpenGroup::FindBot(crew.helpers[self].guid);
    ::Group* const group = bot ? bot->GetGroup() : nullptr;
    std::vector<Mate> mates;
    for (Helper const& helper : crew.helpers)
        mates.push_back({ helper.claimed, helper.claimed && OpenGroup::BetweenMaps(helper.guid),
            crew.ending == End::None ? helper.goneMs : crew.endedMs });
    return EventHelp::WaitsForMate(mates, self, crew.groupId && (!bot || (group && group->GetId() == crew.groupId)));
}

bool EventHelpService::Claim(Helper& helper) const
{
    ::PlayerbotAI* const ai = helper.claimed ? nullptr : OpenGroup::AiOf(OpenGroup::FindBot(helper.guid));
    if (!helper.claimed && !ai)
        return false;
    if (!BotActivityLeaseManager::Instance().TryAcquire(helper.guid, BotActivity::OpenGroup, OpenGroup::kLeaseMs))
        return false;
    if (!helper.claimed)
    {
        helper.claimed = true;
        helper.strategies = OpenGroup::StrategiesOf(ai);
        CountOpenGroup(1);
    }
    return true;
}

// The attack order this service gave, if the bot still has it: it must not run after a boss that goes home.
void EventHelpService::EndStrike(Helper& helper, ::PlayerbotAI* ai)
{
    if (ai && helper.target)
        for (char const* const name : { "attack target", "explicit attack target" })
        {
            auto* const ordered = ai->GetAiObjectContext()->GetValue<ObjectGuid>(name);
            if (ordered->Get().GetRawValue() == helper.target)
                ordered->Set(ObjectGuid());
        }
    helper.target = 0;
}

// Takes back what this service left on the bot, and only that. A parked one keeps the claim of its parking.
void EventHelpService::LetGo(Crew const& crew, Helper& helper, char const* why, uint32_t nowMs)
{
    ::Player* const bot = helper.claimed ? OpenGroup::FindBot(helper.guid) : nullptr;
    ::PlayerbotAI* const ai = OpenGroup::AiOf(bot);
    char const* strategies = "-";
    if (helper.claimed)
    {
        if (::Group* const group = bot ? bot->GetGroup() : nullptr;
            group && OpenGroup::LeavesParty(crew.groupId, group->GetId(), OpenGroup::WithRealPlayer(bot) || BotCommands::IsBotBound(bot)))
            group->RemoveMember(bot->GetObjectGuid(), 0);
        // Offline the core keeps it as a member, so one that is still there takes it out.
        for (Helper const& other : crew.helpers)
        {
            ::Player* const stays = bot || !crew.groupId || other.guid == helper.guid ? nullptr : OpenGroup::FindBot(other.guid);
            ::Group* const group = stays ? stays->GetGroup() : nullptr;
            ObjectGuid const guid(HIGHGUID_PLAYER, helper.guid);
            if (!group || !group->IsMember(guid) || !OpenGroup::MayTakeOut(crew.groupId, stays))
                continue;
            group->RemoveMember(guid, 0);
            break;
        }
        EndWalk(helper, ai, nowMs);
        BotActivityLeaseManager& leases = BotActivityLeaseManager::Instance();
        if (leases.GetActivity(helper.guid) == BotActivity::OpenGroup)
        {
            if (ai)
                ServiceTrip::Wake(ai);
            leases.Release(helper.guid, BotActivity::OpenGroup);
        }
        if (ai)
            strategies = OpenGroup::StrategiesOf(ai) == helper.strategies ? "same" : "changed";
        EndStrike(helper, ai);
        EventEnemies::Instance().LetGo(helper.guid, std::time(nullptr));
        CountOpenGroup(-1);
        helper.claimed = false;
    }
    Row(crew, helper, "left", why);
    TB_LOG_BASIC("TortoiseBots: event help left event=%s number=%u bot=%s role=%s why=%s arrived=%d strategies=%s",
        crew.request.name.c_str(), crew.request.number, helper.name.c_str(), RoleName(helper.role), why, helper.arrived ? 1 : 0, strategies);
}

// ---- the walk ---------------------------------------------------------------

// A forced trip to the gather point, like the town duels': the bot goes there the way it goes anywhere.
bool EventHelpService::Walk(Crew const& crew, Helper& helper, ::Player* bot, int64_t now, uint32_t nowMs)
{
    ::PlayerbotAI* const ai = OpenGroup::AiOf(bot);
    ai::TravelTarget* const target = ServiceTrip::TargetOf(ai);
    if (!target)
        return false;
    Request const& r = crew.request;
    auto* const destination = new ai::TemporaryTravelDestination(ai::WorldPosition(r.map, r.gather.x, r.gather.y, r.gather.z));
    target->SetTarget(destination, destination->getPosition()); // owns it from here
    target->SetForced(true);
    ServiceTrip::DropOld(ai, target);
    ServiceTrip::ForgetFlags(ai);
    ai::AiObjectContext* const context = ai->GetAiObjectContext();
    context->GetValue<ai::GuidPosition>("rpg target")->Reset();
    context->GetValue<ObjectGuid>("attack target")->Set(ObjectGuid());
    helper.trip = true;
    if (!ai->HasStrategy("travel once", BotState::BOT_STATE_NON_COMBAT)) // keeps it fully active, near a player or not
    {
        ai->ChangeStrategy("+travel once", BotState::BOT_STATE_NON_COMBAT);
        helper.travelOnce = true;
    }
    int64_t const leftMs = std::max<int64_t>(0, r.end - now) * 1000 + OpenGroup::kLeaseMs;
    if (Overrides::Service::Instance().Register(helper.guid, bot->GetName(), Overrides::Owner::Go, kReason, nowMs,
        static_cast<uint32_t>(std::min<int64_t>(leftMs, Overrides::kGoMaxMs)), false, helper.travelOnce))
        helper.travelOnce = true; // the owner before us had added it; taking it back is ours now
    ServiceTrip::Wake(ai);
    return true;
}

void EventHelpService::EndWalk(Helper& helper, ::PlayerbotAI* ai, uint32_t nowMs)
{
    Overrides::Record record;
    bool const recorded = Overrides::Service::Instance().Find(helper.guid, record);
    bool const ours = recorded && record.owner == Overrides::Owner::Go && std::string(record.reason) == kReason;
    if (ai && helper.trip && (ours || !recorded))
        if (ai::TravelTarget* const target = ServiceTrip::TargetOf(ai);
            target && target->IsForced() && dynamic_cast<ai::TemporaryTravelDestination*>(target->GetDestination()))
            ServiceTrip::Clear(ai, target);
    // An owner since then that wants "travel once" keeps it and takes it back itself.
    if (ai && helper.travelOnce && !(recorded && !ours && record.travelOnce) &&
        ai->HasStrategy("travel once", BotState::BOT_STATE_NON_COMBAT))
        ai->ChangeStrategy("-travel once", BotState::BOT_STATE_NON_COMBAT);
    if (ours)
        Overrides::Service::Instance().Release(helper.guid, Overrides::Owner::Go, Overrides::How::Exit, nowMs);
    helper.trip = helper.travelOnce = false;
}

// The one that was tried least often. A landing is a search with sight checks, so one a second.
void EventHelpService::Bring(uint32_t passedMs, uint32_t nowMs)
{
    Crew* crew = nullptr;
    Helper* next = nullptr;
    for (Crew& c : m_crews)
        for (Helper& helper : c.helpers)
            if (helper.parked && c.ending == End::None)
            {
                helper.landMs += passedMs;
                if (!next || helper.landTries < next->landTries)
                {
                    crew = &c;
                    next = &helper;
                }
            }
    if (!next)
        return;
    ++next->landTries;
    Request const& r = crew->request;
    if (!BotManager::Instance().LandFarParkedAround(next->guid, r.map, r.gather.x, r.gather.y, r.gather.z,
        static_cast<float>(m_settings.landMinYards), static_cast<float>(m_settings.landMaxYards), nowMs))
        return;
    ::Player* const bot = OpenGroup::FindBot(next->guid);
    if (!bot || !Claim(*next)) // KeepHelpers lets it go
        return;
    next->parked = false;
    TB_LOG_BASIC("TortoiseBots: event help landed event=%s number=%u bot=%s yards=%d tries=%u", r.name.c_str(), r.number,
        next->name.c_str(), static_cast<int>(Yards(bot, r.map, r.gather)), next->landTries);
}

// Walks there, then waits there. If something attacks it, it fights back, and then goes on.
void EventHelpService::Move(Crew& crew, Helper& helper, int64_t now, uint32_t nowMs)
{
    ::Player* const bot = OpenGroup::FindBot(helper.guid);
    ::PlayerbotAI* const ai = OpenGroup::AiOf(bot);
    if (!ai)
        return;
    Request const& r = crew.request;
    StepFacts f;
    f.free = OpenGroup::Present(bot) && bot->IsAlive() && !sServerFacade.IsInCombat(bot);
    if (!f.free)
    {
        if (helper.held && bot->IsInWorld())
            ServiceTrip::Wake(ai); // not a moment later than without the hold
        helper.held = false;
        return;
    }
    f.arrived = helper.arrived;
    f.walking = helper.trip && IsWalking(ServiceTrip::TargetOf(ai), r);
    f.rested = bot->GetHealthPercent() >= kRestedPct && (bot->GetPowerType() != POWER_MANA || bot->GetPowerPercent(POWER_MANA) >= kRestedPct);
    f.yards = Yards(bot, r.map, r.gather);
    f.arriveYards = ArriveYards(helper.place);
    Step const step = StepOf(f);
    helper.held = step == Step::Hold;
    switch (step)
    {
        case Step::None:
            break;
        case Step::Walk:
            Walk(crew, helper, bot, now, nowMs);
            break;
        case Step::Arrive: // the travel code never sees a temporary trip arrive
            EndWalk(helper, ai, nowMs);
            ai->Unmount();
            bot->StopMoving();
            if (!helper.arrived)
                TB_LOG_BASIC("TortoiseBots: event help arrived event=%s number=%u bot=%s role=%s startsInSec=%d", r.name.c_str(),
                    r.number, helper.name.c_str(), RoleName(helper.role), static_cast<int>(r.start - now));
            helper.arrived = true;
            if (helper.seconds < 0)
            {
                helper.seconds = static_cast<int>(WorldTimer::getMSTimeDiff(helper.pickedMs, nowMs) / 1000);
                Row(crew, helper, "arrived", "-");
            }
            break;
        case Step::Hold:
            bot->StopMoving();
            ai->SetActionDuration(kHoldMs);
            break;
    }
}

// The party: those who wait there, once they are two. The tank leads as soon as it is there.
void EventHelpService::Gather(Crew& crew, int64_t now)
{
    std::vector<::Player*> bots;
    std::vector<Member> members;
    ::Group* group = nullptr;
    for (Helper const& helper : crew.helpers)
    {
        ::Player* const bot = helper.claimed ? OpenGroup::FindBot(helper.guid) : nullptr;
        ::Group* const own = bot ? bot->GetGroup() : nullptr;
        if (own && crew.groupId && own->GetId() == crew.groupId)
            group = own;
        Member m;
        m.there = bot && helper.arrived && !helper.leaves && OpenGroup::Present(bot) && bot->IsAlive() && !sServerFacade.IsInCombat(bot) &&
            Yards(bot, crew.request.map, crew.request.gather) <= kThereYards;
        m.tank = helper.role == Role::Tank;
        m.leads = own && group == own && own->IsLeader(bot->GetObjectGuid());
        bots.push_back(bot);
        members.push_back(m);
    }
    // Is one away, between two maps or offline for a moment, the party may still be there with nobody in sight.
    if (!group && std::none_of(crew.helpers.begin(), crew.helpers.end(),
            [](Helper const& helper) { return helper.claimed && !OpenGroup::FindBot(helper.guid); }))
        crew.groupId = 0;
    else if (group && std::any_of(bots.begin(), bots.end(), [group](::Player* bot) { return bot && bot->GetGroup() == group && OpenGroup::WithRealPlayer(bot); }))
        return; // a player has joined: who leads and who comes in is his business
    int const leader = LeaderOf(members, IsSoon(crew.request, now));
    if (leader < 0)
        return;
    ::Player* const wanted = bots[static_cast<size_t>(leader)];
    ::Player* const head = group ? OpenGroup::FindBot(group->GetLeaderGuid().GetCounter()) : wanted; // who can invite
    if (!wanted || !head)
        return;
    uint32_t joined = 0;
    for (size_t i = 0; i < bots.size(); ++i)
    {
        ::Player* const bot = bots[i];
        if (!members[i].there || bot == head || bot->GetGroup())
            continue;
        // Asked again, right before the join.
        bool const ok = OpenGroup::SameSide(OpenGroup::SideOf(head), OpenGroup::SideOf(bot)) &&
            BotCommands::JoinBotToLeadGroup(head, bot);
        joined += ok;
        if (!ok && !crew.joinFailed)
        {
            crew.joinFailed = true;
            TB_LOG_BASIC("TortoiseBots: event help joinFailed event=%s number=%u leader=%s bot=%s", crew.request.name.c_str(),
                crew.request.number, head->GetName(), bot->GetName());
        }
    }
    group = head->GetGroup();
    if (!group)
        return;
    crew.groupId = group->GetId();
    bool const change = wanted != head && wanted->GetGroup() == group;
    if (change)
        group->ChangeLeader(wanted->GetObjectGuid());
    if (joined || change)
        TB_LOG_BASIC("TortoiseBots: event help party event=%s number=%u leader=%s members=%u", crew.request.name.c_str(),
            crew.request.number, (change ? wanted : head)->GetName(), group->GetMembersCount());
}

bool EventHelpService::IsHere(Crew const& crew, ::Unit* enemy) const
{
    Point const& p = crew.request.gather;
    bool fights = false;
    for (Helper const& helper : crew.helpers)
        if (::Player* const bot = helper.claimed ? OpenGroup::FindBot(helper.guid) : nullptr)
            fights = fights || enemy->GetVictim() == bot || bot->GetVictim() == enemy;
    return EventHelp::IsHere(static_cast<float>(enemy->GetDistance3dToCenter(p.x, p.y, p.z)), fights, m_settings);
}

bool EventHelpService::EnemyHere(Crew const& crew) const
{
    for (Helper const& helper : crew.helpers)
    {
        ::Player* const bot = helper.claimed && helper.arrived ? OpenGroup::FindBot(helper.guid) : nullptr;
        ::Map* const map = bot && OpenGroup::Present(bot) && bot->GetMapId() == crew.request.map ? bot->FindMap() : nullptr;
        if (!map)
            continue;
        for (uint64_t const guid : crew.request.enemies)
            if (::Unit* const unit = map->GetUnit(ObjectGuid(guid)); unit && unit->IsInWorld() && unit->IsAlive() && IsHere(crew, unit))
                return true;
        return false; // they are all on the same map
    }
    return false;
}

std::vector<Enemy> EventHelpService::LookAtEnemies(Crew& crew, ::Map* map, ::Player const* healer) const
{
    std::vector<Enemy> enemies;
    bool firstDead = false;
    uint32_t dead = 0, alive = 0;
    for (uint64_t const guid : map ? crew.request.enemies : std::vector<uint64_t>())
    {
        ::Unit* const unit = map->GetUnit(ObjectGuid(guid));
        Enemy e;
        e.guid = guid;
        e.alive = unit && unit->IsInWorld() && unit->IsAlive();
        e.inCombat = e.alive && sServerFacade.IsInCombat(unit);
        e.here = e.alive && IsHere(crew, unit);
        e.onHealer = e.alive && healer && unit->GetVictim() == healer;
        firstDead |= enemies.empty() && unit && !unit->IsAlive();
        dead += unit && !unit->IsAlive();
        alive += e.alive;
        enemies.push_back(e);
    }
    crew.won = IsWon(crew.won, firstDead, dead, alive);
    return enemies;
}

// The boss first (EventHelp::TargetOf). The bots' own combat rules do the rest: the tank taunts what attacks somebody else, the
// healer heals its party.
void EventHelpService::Fight(Crew& crew, uint32_t nowMs)
{
    ::Player* healer = nullptr;
    bool tankThere = false;
    std::vector<std::pair<Helper*, ::Player*>> fighters;
    for (Helper& helper : crew.helpers)
    {
        ::Player* const bot = helper.claimed && helper.arrived && !helper.leaves ? OpenGroup::FindBot(helper.guid) : nullptr;
        if (!bot || !OpenGroup::Present(bot) || !bot->IsAlive() || !OpenGroup::AiOf(bot))
            continue;
        healer = helper.role == Role::Heal ? bot : healer;
        tankThere |= helper.role == Role::Tank;
        fighters.emplace_back(&helper, bot);
    }
    if (fighters.empty())
        return;
    ::Map* const map = fighters.front().second->FindMap();
    if (!map)
        return;
    std::vector<Enemy> const enemies = LookAtEnemies(crew, map, healer);
    for (auto const& [helper, bot] : fighters)
    {
        int const at = TargetOf(enemies, helper->role);
        ::Unit* const unit = at >= 0 ? map->GetUnit(ObjectGuid(enemies[static_cast<size_t>(at)].guid)) : nullptr;
        if (!unit)
            continue;
        ::PlayerbotAI* const ai = OpenGroup::AiOf(bot);
        if (helper->role == Role::Heal)
        {
            // Out of the fight it would stay at the gather point: near enough to heal, then its own rules take over.
            if (!sServerFacade.IsInCombat(bot) && enemies[static_cast<size_t>(at)].inCombat && !bot->IsNonMeleeSpellCasted(false) &&
                bot->GetDistance(unit) > kHealYards)
                bot->GetMotionMaster()->MovePoint(0, unit->GetPositionX(), unit->GetPositionY(), unit->GetPositionZ(),
                    MOVE_PATHFINDING | MOVE_RUN_MODE);
            continue;
        }
        if (!MayStrike(helper->role, tankThere, enemies[static_cast<size_t>(at)].inCombat))
            continue;
        uint64_t const guid = enemies[static_cast<size_t>(at)].guid;
        bool const on = bot->GetVictim() == unit || ai->GetAiObjectContext()->GetValue<::Unit*>("current target")->Get() == unit;
        if (on && helper->target == guid)
            continue;
        if (helper->target == guid && WorldTimer::getMSTimeDiff(helper->orderMs, nowMs) < kOrderMs)
            continue;
        helper->target = guid;
        helper->orderMs = nowMs;
        bot->SetSelectionGuid(unit->GetObjectGuid()); // the order attacks what its giver has selected
        bool const taken = BotCommands::ExecuteQuietAction(ai, "attack my target", ai::Event("event help", "", bot));
        ServiceTrip::Wake(ai);
        if (taken && !crew.fought)
        {
            crew.fought = true;
            TB_LOG_BASIC("TortoiseBots: event help fights event=%s number=%u bot=%s enemy=%u enemies=%u", crew.request.name.c_str(),
                crew.request.number, helper->name.c_str(), unit->GetEntry(), static_cast<uint32_t>(enemies.size()));
        }
    }
}

// It is over: each one leaves as soon as it is out of its fight and it and the others of the party are on a map.
bool EventHelpService::Finish(Crew& crew, uint32_t passedMs, uint32_t nowMs)
{
    crew.endedMs += passedMs;
    for (size_t i = 0; i < crew.helpers.size();)
    {
        Helper& helper = crew.helpers[i];
        ::Player* const bot = helper.claimed ? OpenGroup::FindBot(helper.guid) : nullptr;
        if (StillFinishes(bot && bot->IsInWorld() && bot->IsAlive() && sServerFacade.IsInCombat(bot), crew.endedMs))
        {
            ++i;
            continue;
        }
        if ((helper.claimed && crew.endedMs < OpenGroup::kBetweenMs && OpenGroup::BetweenMaps(helper.guid)) || WaitsForMate(crew, i))
        {
            Claim(helper); // renews it; it is let go when all are back
            ++i;
            continue;
        }
        LetGo(crew, helper, EndName(crew.ending), nowMs);
        crew.helpers.erase(crew.helpers.begin() + static_cast<std::ptrdiff_t>(i));
    }
    return crew.helpers.empty();
}

void EventHelpService::Row(Crew const& crew, Helper const& helper, char const* what, char const* end) const
{
    if (!sPlayerbotAIConfig.hasLog("bot_events.csv"))
        return;
    ::Player* const bot = helper.parked ? sObjectAccessor.FindPlayerNotInWorld(ObjectGuid(HIGHGUID_PLAYER, helper.guid)) :
        OpenGroup::FindBot(helper.guid);
    ::PlayerbotAI* const ai = OpenGroup::AiOf(bot);
    if (!ai)
        return;
    RowFacts f;
    f.event = crew.request.name;
    f.number = crew.request.number;
    f.bot = helper.name;
    f.level = helper.level;
    f.cls = helper.cls;
    f.side = crew.request.side;
    f.role = helper.role;
    f.parked = helper.fromPaper;
    f.seconds = helper.seconds;
    f.deaths = helper.deaths;
    f.end = end;
    sPlayerbotAIConfig.logEvent(ai, "EventHelp", std::string(what), RowText(f));
}

uint32_t EventHelpService::CountThere(Crew const& crew) const
{
    uint32_t there = 0;
    for (Helper const& helper : crew.helpers)
        if (::Player const* const bot = helper.parked ? nullptr : OpenGroup::FindBot(helper.guid); bot && bot->IsInWorld())
            there += IsThere(bot->IsAlive(), Yards(bot, crew.request.map, crew.request.gather),
                Yards(bot, crew.request.map, crew.request.place));
    return there;
}

void EventHelpService::Look(Crew& crew, int64_t now)
{
    Request const& r = crew.request;
    uint32_t const count = static_cast<uint32_t>(crew.helpers.size());
    uint32_t const used = Used();
    uint32_t const averageMs = sWorld.GetAverageDiff();
    Refuse const refuse = RefuseOf(r, count, used, now, averageMs, m_settings);
    if (refuse != crew.refused && refuse != Refuse::None)
        TB_LOG_BASIC("TortoiseBots: event help refused %s why=%s have=%u used=%u max=%u averageTickMs=%u", RequestText(r).c_str(),
            RefuseName(refuse), count, used, m_settings.max, averageMs);
    crew.refused = refuse;
    if (refuse != Refuse::None)
        return;

    LftBotFillService const& roles = LftBotFillService::Instance();
    LookCount look;
    std::vector<Candidate> free;
    std::vector<size_t> noShield; // could tank with a shield from its bags
    auto const add = [&](::Player* bot, bool parked, float order)
    {
        Candidate c;
        c.guid = bot->GetGUIDLow();
        c.side = OpenGroup::SideOf(bot);
        c.level = bot->GetLevel();
        std::string const why = roles.RoleMismatchReason(bot, kLftRoleTank);
        c.tank = why.empty();
        c.heal = roles.RoleMismatchReason(bot, kLftRoleHealer).empty();
        c.parked = parked;
        c.order = order;
        if (!parked && why == "tank-spec without shield equipped")
            noShield.push_back(free.size());
        look.canTank += c.tank;
        look.canHeal += c.heal;
        free.push_back(c);
    };
    BotManager& manager = BotManager::Instance();
    float const limitYards = WalkLimitYards(r, now);
    for (::Player* const bot : manager.GetAllBots())
    {
        if (!bot || !Fits(r, OpenGroup::SideOf(bot), bot->GetLevel()) || !manager.IsRandomBot(bot->GetObjectGuid()) ||
            manager.IsFarParked(bot->GetGUIDLow()) || IsHelper(bot->GetGUIDLow()))
            continue;
        ::PlayerbotAI* const ai = OpenGroup::AiOf(bot);
        if (!ai)
            continue;
        Facts const f = AwakeFacts(bot, ai, r, limitYards);
        Skip const skip = SkipOf(f, limitYards);
        ++look.skipped[static_cast<size_t>(skip)];
        if (skip == Skip::None)
            add(bot, false, f.yards);
    }
    std::vector<::Player*> parked;
    for (::Player* const bot : crew.noLandMs ? std::vector<::Player*>() : manager.GetFarParkedBots())
        if (Fits(r, OpenGroup::SideOf(bot), bot->GetLevel()) && !IsHelper(bot->GetGUIDLow()))
            parked.push_back(bot);
    uint32_t parkedLooks = 0;
    for (size_t left = parked.size(); left && parkedLooks < kMaxParkedLooks; --left)
    {
        std::swap(parked[urand(0, static_cast<uint32_t>(left - 1))], parked[left - 1]);
        ::Player* const bot = parked[left - 1];
        ::PlayerbotAI* const ai = OpenGroup::AiOf(bot);
        if (!ai)
            continue;
        Skip const skip = SkipOf(ParkedFacts(bot, ai), limitYards);
        ++look.skipped[static_cast<size_t>(skip)];
        if (skip != Skip::None)
            continue;
        add(bot, true, static_cast<float>(parkedLooks));
        ++parkedLooks;
    }

    Have have;
    have.count = count;
    for (Helper const& helper : crew.helpers)
    {
        have.tank |= helper.role == Role::Tank;
        have.heal |= helper.role == Role::Heal;
    }
    if (!have.tank && !look.canTank) // as the dungeon finder does it
        for (size_t const i : noShield)
            if (::Player* const bot = OpenGroup::FindBot(free[i].guid);
                bot && roles.EquipBestShieldFromBags(bot) && roles.RoleMismatchReason(bot, kLftRoleTank).empty())
            {
                free[i].tank = true;
                ++look.canTank;
                break;
            }

    uint32_t picked = 0;
    for (Picked const& pick : Pick(free, r, have, Missing(r, count, used, m_settings)))
    {
        Candidate const& c = free[pick.at];
        ::Player* const bot = c.parked ? sObjectAccessor.FindPlayerNotInWorld(ObjectGuid(HIGHGUID_PLAYER, c.guid)) :
            OpenGroup::FindBot(c.guid);
        if (!bot)
            continue;
        Helper helper;
        helper.guid = c.guid;
        helper.name = bot->GetName();
        helper.level = c.level;
        helper.role = pick.role;
        helper.parked = helper.fromPaper = c.parked;
        helper.cls = bot->GetClass();
        helper.pickedMs = WorldTimer::getMSTime();
        helper.place = crew.places++ % kMaxCrew;
        if (!helper.parked && !Claim(helper))
            continue;
        TB_LOG_BASIC("TortoiseBots: event help picked event=%s number=%u bot=%s level=%u side=%s class=%u role=%s from=%s yards=%d",
            r.name.c_str(), r.number, helper.name.c_str(), helper.level, SideName(c.side), static_cast<uint32_t>(bot->GetClass()),
            RoleName(helper.role), c.parked ? "parked" : "awake", c.parked ? -1 : static_cast<int>(c.order));
        Row(crew, helper, "picked", "-");
        crew.helpers.push_back(std::move(helper));
        ++picked;
    }
    // While some are missing there is a look every 5 s: the first one, each that finds somebody, and one a minute.
    if (!picked && crew.looks++ % (60 * 1000 / kPickMs))
        return;
    TB_LOG_BASIC("TortoiseBots: event help look event=%s number=%u have=%u picked=%u | %s", r.name.c_str(), r.number, count, picked,
        LookText(look).c_str());
}

} // namespace TortoiseBots
