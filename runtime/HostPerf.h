#pragma once
// "BOTPERF host" (planner via WOW Desktop, 2026-12-18; AiPlayerbot.BotPerfHost, measurement only): what the module's
// world-thread update costs outside the bot pass. One scope timer per item of BotHostAdapter::OnUpdate,
// BotManager::OnWorldUpdate and the Gear / Lfg / LftFill adapters; every ~30 s one line with each item's calls, avg and
// max us, and the tick's total (should match COREPROF "scripts" minus BOTPERF passUs). World thread only: no locks.
#include <chrono>
#include <cstdint>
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
    Count
};

inline char const* ItemName(Item item)
{
    static char const* const names[Count] = { "drain", "deferredPackets", "leases", "altBot", "downtime",
        "passingBuffs", "botsLoop", "syncNative", "pass", "sweeps", "remoteCommanders", "observedRaids",
        "playerConvenience", "randomBot", "walkTest", "botOrder", "hireProvision", "hireLifecycle", "guildOrders",
        "ahMarket", "ahBot", "bgQueue", "observability", "traces", "gear", "lfg", "lftFill" };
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
    Stat ticks; // the whole host tick: BotHostAdapter::OnUpdate (the Gear / Lfg / LftFill adapters are added per tick)
    uint64_t adaptersUs = 0; // Gear + Lfg + LftFill since the last host tick: folded into that tick's total

    void Add(Item item, uint64_t us)
    {
        items[item].Add(us);
        if (item == Gear || item == Lfg || item == LftFill)
            adaptersUs += us;
    }

    // The end of one BotHostAdapter::OnUpdate taking hostUs: the tick's total takes the adapters since the last one.
    void EndTick(uint64_t hostUs)
    {
        ticks.Add(hostUs + adaptersUs);
        adaptersUs = 0;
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

} // namespace HostPerf
} // namespace TortoiseBots
