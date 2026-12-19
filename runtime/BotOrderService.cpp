#include "BotOrderService.h"

#include "BotManager.h"
#include "BotActivityLease.h"
#include "HireProvisionService.h"
#include "PlayerbotAIStorage.h"
#include "RandomBotService.h"
#include "RandomBotAccountRegistry.h"
#include "AhBotSellerAccount.h"
#include "ClaimLifecycle.h"
#include "HireLifecycle.h"
#include "ObjectMgr.h"
#include "../ai/playerbot/PlayerbotAI.h"
#include "../ai/playerbot/PlayerbotAIConfig.h"
#include "../ai/playerbot/PlayerbotFactory.h"
#include "../ai/playerbot/RandomBotFacade.h"
#include "../ai/playerbot/TravelMgr.h"
#include "../ai/playerbot/WorldPosition.h"
#include "../host/ModuleLog.h"

#include "Database/DBCStores.h"
#include "Log.h"
#include "ObjectAccessor.h"
#include "Player.h"

#include <chrono>
#include <cmath>

namespace TortoiseBots
{

namespace
{
// `.bot make names=`: one style only (BotNames.h order: rp, compound, fun).
uint32_t const kNamesRp[3] = {1, 0, 0};
uint32_t const kNamesCompound[3] = {0, 1, 0};
uint32_t const kNamesFun[3] = {0, 0, 1};

constexpr float kSpotScatterYd = 6.0f;   // at= / near=: bots stand within this of the spot
constexpr float kSpotMaxStepYd = 8.0f;   // a scattered spot whose ground is further off uses the spot itself
}

BotOrderService& BotOrderService::Instance()
{
    static BotOrderService instance;
    return instance;
}

std::string BotOrderService::Start(BotOrder::Request const& request, std::vector<BotOrder::Pick> const& picks, uint32_t seed)
{
    if (m_running)
        return "an order is running: .bot make status, or .bot make stop";
    if (!RandomBotService::Instance().IsPoolAvailable())
        return "the bot pool is not available (a pool reset is running)";
    m_request = request;
    m_entries.clear();
    for (BotOrder::Pick const& p : picks)
    {
        Entry e;
        e.pick = p;
        m_entries.push_back(e);
    }
    m_zonePoints.clear();
    m_zonePointsLoaded = false;
    m_seed = seed;
    m_rng.seed(seed ^ 0x5eedu); // the placement draw, apart from the picks' draw
    m_createMs = kCreateEveryMs;
    m_nextCreate = 0;
    m_running = true;
    sLog.outString("TortoiseBots: bot make started: %u bots, %s, seed %u", uint32(m_entries.size()),
        request.login ? "login" : "create", seed);
    return std::string();
}

void BotOrderService::Stop()
{
    if (!m_running)
        return;
    // Bots already made stay; the queued ones are not made.
    for (Entry& e : m_entries)
        if (e.step == Step::Queued)
            Fail(e, "stopped");
    sLog.outString("TortoiseBots: bot make stopped");
}

std::string BotOrderService::Status() const
{
    if (m_entries.empty())
        return "Bot make: no order yet.";
    uint32_t queued = 0, busy = 0, done = 0, failed = 0;
    for (Entry const& e : m_entries)
    {
        if (e.step == Step::Queued)
            ++queued;
        else if (e.step == Step::Done)
            ++done;
        else if (e.step == Step::Failed)
            ++failed;
        else
            ++busy;
    }
    return std::string("Bot make ") + (m_running ? "running" : "finished") + ": " + std::to_string(done) + " made, " +
        std::to_string(busy) + " in progress, " + std::to_string(queued) + " queued, " + std::to_string(failed) +
        " failed, of " + std::to_string(m_entries.size()) + " (seed " + std::to_string(m_seed) + ").";
}

std::string BotOrderService::Relogin(std::string const& name, bool park)
{
    std::string fixed = name;
    if (fixed.empty() || !normalizePlayerName(fixed))
        return "not a character name";
    ObjectGuid const guid = sObjectMgr.GetPlayerGuidByName(fixed);
    if (guid.IsEmpty())
        return "no such character";
    uint32_t const guidLow = guid.GetCounter();
    if (sObjectAccessor.FindPlayerNotInWorld(guid) || BotManager::Instance().IsBot(guid))
        return "already online";
    for (Relog const& r : m_relogs)
        if (r.guid == guid)
            return "its login is under way";
    // Only the module's own pool characters: never a player's, a guild's claimed bot or the auction seller.
    uint32_t const accountId = sObjectMgr.GetPlayerAccountIdByGUID(guid);
    if (!accountId || !RandomBotAccountRegistry::Instance().IsRegistered(accountId))
        return "not a pool bot (its account is not a pool account)";
    if (AhBotSellerAccount::Instance().IsSellerGuid(guidLow))
        return "the auction seller";
    if (ClaimLifecycle::Instance().IsClaimed(guidLow))
        return "a guild's claimed bot";
    // As the make order's own logins (CreateNext): a pool bot holds the Grinding lease.
    if (!BotActivityLeaseManager::Instance().TryAcquire(guidLow, BotActivity::Grinding, 0))
        return "its activity lease is taken";
    if (!BotManager::Instance().AddRandomBot(accountId, guid))
    {
        BotActivityLeaseManager::Instance().Release(guidLow, BotActivity::Grinding);
        return "the login could not start";
    }
    if (park)
        BotManager::Instance().ParkBot(guid);
    RandomBotService::Instance().RosterAdd(guidLow); // a `.bot make login` character is the driver's: the roster
    m_relogs.push_back(Relog{guid, fixed, 0});
    return std::string();
}

std::string BotOrderService::RelogBot(std::string const& name)
{
    std::string fixed = name;
    if (fixed.empty() || !normalizePlayerName(fixed))
        return "not a character name";
    Player* const bot = sObjectAccessor.FindPlayerByName(fixed.c_str());
    if (!bot)
        return "not online";
    ObjectGuid const guid = bot->GetObjectGuid();
    uint32_t const guidLow = guid.GetCounter();
    if (!BotManager::Instance().IsBot(guid))
        return "not a module bot";
    for (RelogOut const& r : m_relogOuts)
        if (r.guid == guid)
            return "its relog is under way";
    for (Relog const& r : m_relogs)
        if (r.guid == guid)
            return "its login is under way";
    // What Relogin takes back in, checked before the logout so a refused relog leaves the bot where it is.
    uint32_t const accountId = sObjectMgr.GetPlayerAccountIdByGUID(guid);
    if (!accountId || !RandomBotAccountRegistry::Instance().IsRegistered(accountId))
        return "not a pool bot (its account is not a pool account)";
    if (AhBotSellerAccount::Instance().IsSellerGuid(guidLow))
        return "the auction seller";
    if (ClaimLifecycle::Instance().IsClaimed(guidLow))
        return "a guild's claimed bot";
    if (HireLifecycle::Instance().IsHired(guid))
        return "a hire (its logout ends the hire)";
    if (!BotManager::Instance().RemoveBot(guid, true))
        return "RemoveBot found no removable record";
    m_relogOuts.push_back(RelogOut{guid, fixed, 0});
    return std::string();
}

void BotOrderService::UpdateRelogOuts(uint32_t diff)
{
    for (auto it = m_relogOuts.begin(); it != m_relogOuts.end();)
    {
        it->ms += diff;
        if (!sObjectAccessor.FindPlayerNotInWorld(it->guid) && !BotManager::Instance().IsBot(it->guid))
        {
            std::string const why = Relogin(it->name, false);
            if (why.empty())
            {
                // By guid, not back(): Relogin's success need not be the last entry pushed (wow, review).
                for (Relog& r : m_relogs)
                    if (r.guid == it->guid)
                        r.relog = true;
                sLog.outString("TortoiseBots: bot relog: %s logged out after %u ms, login started", it->name.c_str(),
                    it->ms);
            }
            else
                sLog.outString("TortoiseBots: bot relog: %s refused (logged out, its login: %s)", it->name.c_str(),
                    why.c_str());
            it = m_relogOuts.erase(it);
            continue;
        }
        if (it->ms >= kStepTimeoutMs)
        {
            sLog.outString("TortoiseBots: bot relog: %s refused (it never left the world in %u s)", it->name.c_str(),
                kStepTimeoutMs / 1000);
            it = m_relogOuts.erase(it);
            continue;
        }
        ++it;
    }
}

void BotOrderService::UpdateRelogs(uint32_t diff)
{
    for (auto it = m_relogs.begin(); it != m_relogs.end();)
    {
        it->ms += diff;
        Player* const bot = sObjectAccessor.FindPlayer(it->guid);
        if (bot && bot->IsInWorld() && !bot->IsBeingTeleported() && PlayerbotAIStorage::Instance().GetAI(bot))
        {
            Group const* const group = bot->GetGroup();
            sLog.outString(it->relog ? "TortoiseBots: bot relog: %s back in the world at %.1f %.1f %.1f map %u instance %u%s%s"
                : "TortoiseBots: make login: %s logged in at %.1f %.1f %.1f map %u instance %u%s%s",
                it->name.c_str(), bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(), bot->GetMapId(),
                bot->GetInstanceId(), group ? ", in its party" : ", no party",
                BotManager::Instance().IsParked(it->guid) ? ", parked" : "");
            it = m_relogs.erase(it);
            continue;
        }
        if (it->ms >= kStepTimeoutMs)
        {
            sLog.outString(it->relog ? "TortoiseBots: bot relog: %s refused (it never came into the world in %u s)"
                : "TortoiseBots: make login: %s refused (it never came into the world in %u s)",
                it->name.c_str(), kStepTimeoutMs / 1000);
            it = m_relogs.erase(it);
            continue;
        }
        ++it;
    }
}

void BotOrderService::Update(uint32_t diff)
{
    if (!m_relogOuts.empty())
        UpdateRelogOuts(diff);
    if (!m_relogs.empty())
        UpdateRelogs(diff);
    if (!m_running)
        return;
    m_createMs += diff;
    if (m_createMs >= kCreateEveryMs && m_nextCreate < m_entries.size())
    {
        m_createMs = 0;
        auto const start = std::chrono::steady_clock::now();
        CreateNext();
        m_costCreate.Add(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() - start).count()));
    }
    m_costLineMs += diff;
    if (m_costLineMs >= 60000)
        CostLine("the last minute");
    bool open = m_nextCreate < m_entries.size();
    uint32_t kitBudget = 1;
    for (Entry& e : m_entries)
    {
        if (e.step == Step::WaitWorld || e.step == Step::WaitPlace || e.step == Step::WaitFinish)
            StepEntry(e, diff, kitBudget);
        if (e.step != Step::Done && e.step != Step::Failed)
            open = true;
    }
    if (!open)
    {
        m_running = false;
        Report();
        CostLine("the order's end");
    }
}

void BotOrderService::CreateNext()
{
    // A queued entry Stop() failed is skipped.
    while (m_nextCreate < m_entries.size() && m_entries[m_nextCreate].step != Step::Queued)
        ++m_nextCreate;
    if (m_nextCreate >= m_entries.size())
        return;
    Entry& e = m_entries[m_nextCreate++];
    HireSelection sel;
    sel.classId = e.pick.cls;
    sel.race = e.pick.race;
    sel.gender = e.pick.gender;
    sel.role = e.pick.role;
    sel.specIndex = e.pick.specIndex;
    sel.level = e.pick.level;
    switch (m_request.names)
    {
        case BotOrder::Names::Rp: sel.nameWeights = kNamesRp; break;
        case BotOrder::Names::Compound: sel.nameWeights = kNamesCompound; break;
        case BotOrder::Names::Fun: sel.nameWeights = kNamesFun; break;
        default: break;
    }
    if (!HireProvisionService::Instance().CreateOrderedCharacter(sel, e.accountId, e.guid))
    {
        if (HireProvisionService::Instance().LastCreateMintPending())
        {
            // A fresh pool account is still being written (BotOrderNoWaitMint): the same entry goes again at the
            // next creation slot instead of the world thread waiting for it.
            --m_nextCreate;
            ++m_mintWaits;
            return;
        }
        Fail(e, "the character could not be created (no pool account with room, or no free name)");
        return;
    }
    RandomBotService::Instance().AddOrderedCandidate(e.accountId, e.guid, e.pick.race);
    // The login's fresh-bot seeding (a random start level and its gear) is for the pool's own
    // bots: this one gets the order's level and kit once it is in the world (Kit).
    sRandomBotFacade.SetValue(e.guid.GetCounter(), "levelSeeded", 1);
    sRandomBotFacade.SetValue(e.guid.GetCounter(), "seeded", 1);
    // As the pool's own logins (MaintainOnlinePool): a pool bot holds the Grinding lease.
    uint32_t const guidLow = e.guid.GetCounter();
    if (!BotActivityLeaseManager::Instance().TryAcquire(guidLow, BotActivity::Grinding, 0))
    {
        Fail(e, "its activity lease is taken");
        return;
    }
    if (!BotManager::Instance().AddRandomBot(e.accountId, e.guid))
    {
        BotActivityLeaseManager::Instance().Release(guidLow, BotActivity::Grinding);
        Fail(e, "the login could not start");
        return;
    }
    e.step = Step::WaitWorld;
    e.stepMs = 0;
}

void BotOrderService::StepEntry(Entry& e, uint32_t diff, uint32_t& kitBudget)
{
    e.stepMs += diff;
    Player* bot = sObjectAccessor.FindPlayer(e.guid);
    bool const ready = bot && bot->IsInWorld() && !bot->IsBeingTeleported();
    if (e.step == Step::WaitWorld)
    {
        PlayerbotAI* ai = ready ? PlayerbotAIStorage::Instance().GetAI(bot) : nullptr;
        if (!ai)
        {
            if (e.stepMs >= kStepTimeoutMs)
                Fail(e, "it never came into the world");
            return;
        }
        if (!kitBudget)
            return;
        --kitBudget;
        e.name = bot->GetName();
        auto const kitStart = std::chrono::steady_clock::now();
        Kit(e, bot);
        auto const placeStart = std::chrono::steady_clock::now();
        m_costKit.Add(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
            placeStart - kitStart).count()));
        bool const placed = Place(e, bot);
        m_costPlace.Add(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() - placeStart).count()));
        if (placed)
        {
            e.step = Step::WaitPlace;
            e.stepMs = 0;
            return;
        }
        Finish(e, bot);
        return;
    }
    if (e.step == Step::WaitFinish)
    {
        bool const timedOut = e.stepMs >= kStepTimeoutMs;
        if (!ready && !timedOut)
            return; // a moment out of the world: the played-time check waits for it
        Finish(e, ready ? bot : nullptr, timedOut);
        return;
    }
    // WaitPlace: on the order's map and the move done.
    if (ready && bot->GetMapId() == e.placeMap)
    {
        Finish(e, bot);
        return;
    }
    if (e.stepMs >= kStepTimeoutMs)
    {
        // Made and kitted, only not where asked: counted made, the reason logged.
        sLog.outString("TortoiseBots: bot make %s: the move to its place did not finish, left where it is", e.name.c_str());
        Finish(e, bot && bot->IsInWorld() ? bot : nullptr, true);
    }
}

void BotOrderService::Kit(Entry& e, Player* bot)
{
    PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot);
    uint8 tier = 0;
    if (m_request.gear == BotOrder::Gear::Tier)
    {
        if (e.pick.level == BotOrder::kMaxLevel && sPlayerbotAIConfig.hireGearTiersEnabled)
            tier = static_cast<uint8>(m_request.gearValue);
        else
            TB_LOG_DETAIL("TortoiseBots: bot make %s: tier gear needs level 60 and AiPlayerbot.HireGearTiersEnabled, normal gear instead",
                bot->GetName());
    }
    // Level, the spec's talents, spells and the level's gear (a hire's provisioning).
    HireProvisionService::Instance().ProvisionOrderedBot(bot, ai, e.pick.level, e.pick.role, e.pick.specIndex, tier);
    PlayerbotFactory factory(bot, bot->GetLevel());
    // What the login gives a pool bot of this level, which it skipped at level 1: skills and
    // professions, the profession tools, a mount from 18.
    factory.InitAllSkills();
    factory.AddTools();
    if (bot->GetLevel() >= 18)
        factory.InitMounts();
    factory.EnsureSpecializations();
    if (m_request.gear == BotOrder::Gear::Quality)
        factory.AutogearOwned(m_request.gearValue, 0);
    else if (m_request.gear == BotOrder::Gear::Ilvl)
        factory.AutogearOwned(4, m_request.gearValue);
    bot->SaveToDB();
    sLog.outString("TortoiseBots: bot make %s: %s", bot->GetName(), BotOrder::Describe(e.pick).c_str());
}

bool BotOrderService::Place(Entry& e, Player* bot)
{
    float x = 0, y = 0, z = 0;
    uint32_t map = 0;
    switch (m_request.place)
    {
        case BotOrder::Place::At:
        case BotOrder::Place::Near:
        {
            map = m_request.map;
            x = m_request.x;
            y = m_request.y;
            z = m_request.z;
            // A few yards apart, on the ground there; the spot itself where that ground is unclear.
            std::uniform_real_distribution<float> angle(0.0f, 6.2831853f), dist(0.0f, kSpotScatterYd);
            float const a = angle(m_rng), d = dist(m_rng);
            ai::WorldPosition spread(map, x + d * std::cos(a), y + d * std::sin(a), z + 2.0f);
            float const ground = spread.getHeight();
            if (std::fabs(ground - z) <= kSpotMaxStepYd)
            {
                x = spread.getX();
                y = spread.getY();
                z = ground + 0.5f;
            }
            break;
        }
        case BotOrder::Place::Zone:
        {
            if (!m_zonePointsLoaded)
            {
                m_zonePointsLoaded = true;
                auto& travelMgr = MaNGOS::Singleton<ai::TravelMgr>::Instance();
                ai::PlayerTravelInfo info(bot);
                for (ai::TravelDestination* destination :
                    travelMgr.GetDestinations(info, (uint32)ai::TravelDestinationPurpose::GenericRpg, {}, false, 0))
                {
                    if (!destination)
                        continue;
                    for (ai::WorldPosition* point : destination->GetPoints())
                    {
                        if (!point || point->getAreaFlag() == 0)
                            continue;
                        AreaTableEntry const* area = point->GetArea();
                        if (area && (area->ZoneId ? area->ZoneId : area->Id) == m_request.zone)
                            m_zonePoints.push_back(point);
                    }
                }
                sLog.outString("TortoiseBots: bot make: zone %u has %u travel points to place bots on", m_request.zone,
                    uint32(m_zonePoints.size()));
            }
            if (m_zonePoints.empty())
            {
                sLog.outString("TortoiseBots: bot make %s: zone %u has no travel points, left where it is", bot->GetName(),
                    m_request.zone);
                return false;
            }
            ai::WorldPosition const* point =
                m_zonePoints[std::uniform_int_distribution<size_t>(0, m_zonePoints.size() - 1)(m_rng)];
            map = point->getMapId();
            x = point->getX();
            y = point->getY();
            z = point->getZ();
            break;
        }
        case BotOrder::Place::Default:
        default:
            // As the login scatter does for a pool bot of 10+: a zone that fits its level.
            if (bot->GetLevel() >= 10 && BotManager::Instance().TeleportToLevelFittingZone(bot))
            {
                e.placeMap = bot->GetTeleportDest().mapId;
                return true;
            }
            return false;
    }
    if (!bot->TeleportTo(map, x, y, z, bot->GetOrientation(), 0))
    {
        sLog.outString("TortoiseBots: bot make %s: the move to map %u %.1f %.1f %.1f failed, left where it is",
            bot->GetName(), map, x, y, z);
        return false;
    }
    e.placeMap = map;
    return true;
}

void BotOrderService::Finish(Entry& e, Player* bot, bool timedOut)
{
    if (m_request.login)
    {
        e.step = Step::Done;
        // `park` (BotParkPolicy.h): held where it stands until it is bound.
        if (m_request.park)
            BotManager::Instance().ParkBot(e.guid);
        return;
    }
    // Create mode: the next login after a restart takes a character with no played time and no seeding
    // mark (in memory only) for a fresh pool bot and re-seeds its level and gear (NeedsInitialGearSeeding):
    // so it logs out only once it has played a second (wow review). A bot not in the world (a timed-out
    // move) is logged out anyway.
    if (bot && !timedOut && bot->GetTotalPlayedTime() == 0)
    {
        if (e.step != Step::WaitFinish)
        {
            e.step = Step::WaitFinish;
            e.stepMs = 0;
        }
        return;
    }
    e.step = Step::Done;
    if (bot)
        bot->SaveToDB();
    BotManager::Instance().RemoveBot(e.guid, true);
    BotActivityLeaseManager::Instance().Release(e.guid.GetCounter(), BotActivity::Grinding); // as the pool's own logouts
    // Not a quick logout the ladder sets aside for an hour.
    RandomBotService::Instance().ForgetDeliberateLogout(e.guid);
}

void BotOrderService::Fail(Entry& e, std::string const& why)
{
    e.step = Step::Failed;
    e.why = why;
    if (why != "stopped")
        sLog.outString("TortoiseBots: bot make failed for %s: %s", BotOrder::Describe(e.pick).c_str(), why.c_str());
}

void BotOrderService::CostLine(char const* when)
{
    m_costLineMs = 0;
    if (!m_costCreate.calls && !m_costKit.calls && !m_mintWaits)
        return;
    auto avg = [](CostPart const& p) { return p.calls ? static_cast<unsigned long long>(p.totalUs / p.calls) : 0ULL; };
    sLog.outString("TortoiseBots: bot make cost (%s): create %u avg %llu us max %llu us, kit %u avg %llu us max %llu us, "
        "place %u avg %llu us max %llu us, %u creations waited for a fresh account", when,
        m_costCreate.calls, avg(m_costCreate), static_cast<unsigned long long>(m_costCreate.maxUs),
        m_costKit.calls, avg(m_costKit), static_cast<unsigned long long>(m_costKit.maxUs),
        m_costPlace.calls, avg(m_costPlace), static_cast<unsigned long long>(m_costPlace.maxUs), m_mintWaits);
    m_costCreate = {};
    m_costKit = {};
    m_costPlace = {};
    m_mintWaits = 0;
}

void BotOrderService::Report() const
{
    uint32_t done = 0, failed = 0;
    for (Entry const& e : m_entries)
        (e.step == Step::Done ? done : failed) += 1;
    sLog.outString("TortoiseBots: bot make finished: %u made, %u failed, of %u (seed %u, %s)", done, failed,
        uint32(m_entries.size()), m_seed, m_request.login ? "logged in" : "created and logged out");
}

} // namespace TortoiseBots
