#pragma once
// "BOTPERF host" (planner via WOW Desktop, 2026-12-18; AiPlayerbot.BotPerfHost, measurement only): what the module's
// world-thread update costs outside the bot pass. One scope timer per item of BotHostAdapter::OnUpdate,
// BotManager::OnWorldUpdate and the Gear / Lfg / LftFill adapters; every ~30 s one line with each item's calls, avg and
// max us, and the tick's total (should match COREPROF "scripts" minus BOTPERF passUs). World thread only: no locks.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>

namespace TortoiseBots {
namespace HostPerf {

enum Item : uint8_t
{
    Drain,            // the command drain (BotChatAdapter::DrainQueuedCommands)
    DeferredPackets,  // BotPacketAdapter::DrainDeferredPackets
    Leases,           // BotActivityLeaseManager::Update
    AltBot,
    Downtime,
    PassingBuffs,
    TownDuels,
    OpenGroups,
    EventHelp,
    BotsLoop,         // OnWorldUpdate's m_bots lifecycle loop
    SyncNative,       // keep-out tick + sRandomBotFacade.SyncNativePlayers
    Pass,             // UpdateBots (BOTPERF passUs)
    Sweeps,           // SweepDead / Stranded / AbandonedInstance / OrphanedGroups, the note drain, auto tests, master view
    RemoteCommanders,
    ObservedRaids,
    PlayerConvenience,
    RandomBot,
    WalkTest,
    BotOrder,
    HireProvision,
    HireLifecycle,
    GuildOrders,
    AhMarket,
    AhBot,
    BattlegroundQueue,
    Observability,
    Traces,           // run-given items cleanup, RunTrace, WhyTrace, DecisionCapture
    Gear,             // BotGearAdapter::OnUpdate
    Lfg,              // BotLfgAdapter::OnUpdate
    LftFill,          // LftFillAdapter::OnUpdate
    RandomPrices,     // inside RandomBot: the auction price copy, every AuctionPriceRefreshInterval
    RandomCreate,     // inside RandomBot, once per round: new characters and the lineages
    RandomUpkeep,     // inside RandomBot, once per round: who is there, the ladder line, logins
    Count
};

inline char const* ItemName(Item item)
{
    static char const* const names[Count] = { "drain", "deferredPackets", "leases", "altBot", "downtime",
        "passingBuffs", "townDuels", "openGroups", "eventHelp", "botsLoop", "syncNative", "pass", "sweeps", "remoteCommanders", "observedRaids",
        "playerConvenience", "randomBot", "walkTest", "botOrder", "hireProvision", "hireLifecycle", "guildOrders",
        "ahMarket", "ahBot", "bgQueue", "observability", "traces", "gear", "lfg", "lftFill",
        "randomPrices", "randomCreate", "randomUpkeep" };
    return item < Count ? names[item] : "?";
}

struct Stat
{
    uint32_t calls = 0;
    uint64_t usSum = 0;
    uint64_t usMax = 0;

    void Add(uint64_t us)
    {
        ++calls;
        usSum += us;
        if (us > usMax)
            usMax = us;
    }
};

struct Window
{
    Stat items[Count];
    uint64_t tickUs[Count] = {}; // C0a: this host tick's time per item (cleared at EndTick), for "BOTPERF slow"
    Stat ticks; // the whole host tick: BotHostAdapter::OnUpdate (the Gear / Lfg / LftFill adapters are added per tick)
    uint64_t adaptersUs = 0; // Gear + Lfg + LftFill since the last host tick: folded into that tick's total

    void Add(Item item, uint64_t us)
    {
        items[item].Add(us);
        tickUs[item] += us;
        if (item == Gear || item == Lfg || item == LftFill)
            adaptersUs += us;
    }

    // The end of one BotHostAdapter::OnUpdate taking hostUs: the tick's total takes the adapters since the last one.
    void EndTick(uint64_t hostUs)
    {
        ticks.Add(hostUs + adaptersUs);
        adaptersUs = 0;
        for (uint64_t& us : tickUs)
            us = 0;
    }

    void Reset() { *this = Window(); }

    // "BOTPERF host ticks= totalAvgUs= totalMaxUs= passAvgUs= nonPassAvgUs= items=<name>:<calls>/<avgUs>/<maxUs>,.."
    // Items not called in the window are left out. Averages are per call; totalAvg and passAvg per tick, so
    // nonPassAvgUs = total - pass per tick (the "scripts minus passUs" check).
    std::string Line() const
    {
        uint64_t const n = ticks.calls;
        auto per = [n](uint64_t sum) { return std::to_string(n ? sum / n : 0u); };
        uint64_t const passSum = items[Pass].usSum;
        std::string line = "BOTPERF host ticks=" + std::to_string(n) + " totalAvgUs=" + per(ticks.usSum) +
            " totalMaxUs=" + std::to_string(ticks.usMax) + " passAvgUs=" + per(passSum) + " nonPassAvgUs=" +
            per(ticks.usSum > passSum ? ticks.usSum - passSum : 0u) + " items=";
        bool first = true;
        for (int i = 0; i < Count; ++i)
        {
            Stat const& s = items[i];
            if (!s.calls)
                continue;
            line += (first ? "" : ",") + std::string(ItemName(static_cast<Item>(i))) + ":" + std::to_string(s.calls) +
                "/" + std::to_string(s.usSum / s.calls) + "/" + std::to_string(s.usMax);
            first = false;
        }
        if (first)
            line += "-";
        return line;
    }
};

// The window (world thread only).
inline Window& Current()
{
    static Window window;
    return window;
}

// Whether the line is on: BotHostAdapter sets it once at load (AiPlayerbot.BotPerfHost).
inline bool& On()
{
    static bool on = false;
    return on;
}

inline uint64_t NowUs()
{
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

// Times one item from here to the end of the scope, while the line is on (else one bool read).
class Scope
{
public:
    explicit Scope(Item item) : m_item(item), m_startUs(On() ? NowUs() : 0) {}
    ~Scope()
    {
        if (m_startUs)
            Current().Add(m_item, NowUs() - m_startUs);
    }
    Scope(Scope const&) = delete;
    Scope& operator=(Scope const&) = delete;

private:
    Item m_item;
    uint64_t m_startUs;
};

// C0a "BOTPERF slow" (AiPlayerbot.BotPerfSlowMs, default 0 = off; needs BotPerfHost): one line for each world tick at
// least that long, with where the module's time in it went. The module runs inside World::Update, so a tick's length
// is known only at the next one (its diff): each host tick's parts are kept and the next tick prints them when its
// diff is over the threshold, under the finished tick's number (World::m_worldLoopCounter, the same number as the
// core's "COREPROF slow" line). The threshold is read at load and on `.reload config` (BotHostAdapter).
inline std::atomic<uint32_t>& SlowMs()
{
    static std::atomic<uint32_t> ms{0}; // T4: locked (an atomic)
    return ms;
}

inline bool SlowOn()
{
    return On() && SlowMs().load(std::memory_order_relaxed) != 0;
}

// "<name>:<us>,.." for the three longest items of one host tick (nested items overlap: pass is inside its caller's
// time), or "-".
inline std::string TopItems(uint64_t const (&tickUs)[Count])
{
    int top[3] = {-1, -1, -1};
    for (int i = 0; i < Count; ++i)
    {
        if (!tickUs[i])
            continue;
        int at = i;
        for (int& slot : top)
            if (slot < 0 || tickUs[at] > tickUs[slot])
                std::swap(at, slot);
    }
    std::string text;
    for (int i : top)
        if (i >= 0)
            text += (text.empty() ? "" : ",") + std::string(ItemName(static_cast<Item>(i))) + ":" +
                std::to_string(tickUs[i]);
    return text.empty() ? std::string("-") : text;
}

// One finished host tick's parts, kept for the next tick (world thread only).
struct SlowLine
{
    uint32_t tick = 0; // World::m_worldLoopCounter of the finished tick (0: none kept)
    uint64_t hostUs = 0;
    uint64_t itemUs[Count] = {};
    uint64_t prePassUs = 0, turnsUs = 0, removalsUs = 0, reportUs = 0, budgetUs = 0;
    bool budgetHit = false;
    uint32_t turns = 0;
    uint64_t worstUs = 0;
    uint32_t worstGuid = 0, worstClass = 0, worstLevel = 0, worstMap = 0, worstZone = 0;
    std::string worstTopCalls = "-";
    int32_t worstTargetEntry = 0;
    float worstTargetYd = -1.0f;
};

inline SlowLine& LastSlow()
{
    static SlowLine line; // T4: world-thread
    return line;
}

// The bot pass's parts in this host tick. The pass's own fields are written by the world thread only; the worst turn
// and the turn count may be written by a parallel phase's runners (atomics, and a lock only for a new worst turn).
struct SlowTick
{
    uint64_t prePassUs = 0;   // Maintain + StartThinkPoolOnce, before the pass timer starts
    uint64_t turnsUs = 0;     // the pool's turn loop (Pass 2)
    uint64_t removalsUs = 0;  // the pending removals' drain
    uint64_t reportUs = 0;    // the 30 s BOTPERF / BOTPROF / BOTINST lines (0 in a tick that printed none)
    uint64_t budgetUs = 0;    // the pass's pool budget (0: none)
    bool budgetHit = false;
    std::atomic<uint32_t> turns{0};
    std::atomic<uint64_t> worstUs{0};
    std::mutex worstLock;     // T4: locked (guards the worst turn's fields below)
    uint32_t worstGuid = 0;
    uint32_t worstClass = 0;
    uint32_t worstLevel = 0;
    uint32_t worstMap = 0;
    uint32_t worstZone = 0;
    std::string worstTopCalls = "-";
    int32_t worstTargetEntry = 0;
    float worstTargetYd = -1.0f;

    // World thread, at the end of the host tick: hand the parts to the kept line and start the next tick clean.
    void TakeInto(SlowLine& line)
    {
        line.prePassUs = prePassUs;
        line.turnsUs = turnsUs;
        line.removalsUs = removalsUs;
        line.reportUs = reportUs;
        line.budgetUs = budgetUs;
        line.budgetHit = budgetHit;
        line.turns = turns.load(std::memory_order_relaxed);
        line.worstUs = worstUs.load(std::memory_order_relaxed);
        {
            std::lock_guard<std::mutex> guard(worstLock);
            line.worstGuid = worstGuid;
            line.worstClass = worstClass;
            line.worstLevel = worstLevel;
            line.worstMap = worstMap;
            line.worstZone = worstZone;
            line.worstTopCalls.swap(worstTopCalls);
            line.worstTargetEntry = worstTargetEntry;
            line.worstTargetYd = worstTargetYd;
        }
        Reset();
    }

    void Reset()
    {
        prePassUs = turnsUs = removalsUs = reportUs = budgetUs = 0;
        budgetHit = false;
        turns.store(0, std::memory_order_relaxed);
        worstUs.store(0, std::memory_order_relaxed);
        std::lock_guard<std::mutex> guard(worstLock);
        worstGuid = worstClass = worstLevel = worstMap = worstZone = 0;
        worstTopCalls = "-";
        worstTargetEntry = 0;
        worstTargetYd = -1.0f;
    }
};

inline SlowTick& Slow()
{
    static SlowTick tick; // T4: locked (atomics and worstLock)
    return tick;
}

} // namespace HostPerf
} // namespace TortoiseBots
