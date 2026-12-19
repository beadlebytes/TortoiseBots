#pragma once

#include <atomic>

// T5-W W1, the world turns' audit (planner, "Bot module - T5 parallel world bot turns", section T5-W). No change in
// behaviour: with AiPlayerbot.ParallelWorldTurns = 1 every due world bot (a continent, not a dungeon) is put in a tier
// each pass, and the turns of tiers P1 and P2 run as before, on the world thread, in queue order, under the phase flag
// in observe-only mode (T4ParallelAudit.h): every guard their code reaches logs a "T5 unsafe:" line, and a deferral
// site counts the serial turn it would ask instead of asking it.
//   P1: an interior bot (all 8 compass points at R + kProbeMarginYd read its zone), batched by (Map object, zone).
//   P2: the rest of the world bots that may run in a phase, batched by Map object.
//   P3: the serial rest (a teleport, taxi or transport, dead, queued chat commands, a group or master change, a
//       serial-turn ask, a group or master on another Map object).
// A group's members (and the bot's master) must share the P1 batch, else the bot drops to P2 (same Map) or P3.
//
// Plain C++ here (tools/test_t5_audit.cpp); the scan, the probes and the lines are BotManager.cpp's.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

class Player;

namespace TortoiseBots
{
namespace T5
{

enum class Tier : std::uint8_t { None = 0, P1 = 1, P2 = 2, P3 = 3 };

// Why a world turn is in P3.
enum class Rest : std::uint8_t
{
    None = 0,
    Moving,        // teleporting, on a taxi or on a transport
    LifeState,     // dead, a ghost, or asked to resurrect (T4s S-a)
    Commands,      // chat commands queued (T4s S-a 2)
    MayLeave,      // may leave its group on its own (T4s S-a 4)
    Human,         // a real player in its group, or its master (T4's rule: MasterChangePending's humanInGroup, and an
                   // ungrouped master; named apart so the share of world turns it keeps serial shows)
    MasterPending, // a master change due in the turn (T4.2)
    Grids,         // W2: an unloaded grid within 250 yd and no pre-load left this pass (kPreloadGridsPerPass)
    SerialAsk,     // a serial turn asked by its last turn (T4s S-b)
    GroupMaps,     // a group member on another Map object, or teleporting
    MasterMap,     // the master on another Map object
    Count
};

inline char const* RestName(Rest r)
{
    switch (r)
    {
        case Rest::Moving: return "moving";
        case Rest::LifeState: return "lifeState";
        case Rest::Commands: return "commands";
        case Rest::MayLeave: return "mayLeave";
        case Rest::Grids: return "grids";
        case Rest::Human: return "human";
        case Rest::MasterPending: return "masterPending";
        case Rest::SerialAsk: return "serialAsk";
        case Rest::GroupMaps: return "groupMaps";
        case Rest::MasterMap: return "masterMap";
        default: return "none";
    }
}

// The batch key: tier << 56 | map id (16 bits) << 40 | the Map object's instance id (8 bits: a continent's part is
// 0, or 1-17 with Continents.Instanciate 1) << 32 | zone (P1 only). 0 = not a world turn, or P3.
inline std::uint64_t PackKey(Tier tier, std::uint32_t mapId, std::uint32_t instanceId, std::uint32_t zone)
{
    if (tier != Tier::P1 && tier != Tier::P2)
        return 0;
    return (static_cast<std::uint64_t>(tier) << 56) | (static_cast<std::uint64_t>(mapId & 0xFFFFu) << 40) |
        (static_cast<std::uint64_t>(instanceId & 0xFFu) << 32) | (tier == Tier::P1 ? zone : 0u);
}
inline Tier KeyTier(std::uint64_t key) { return static_cast<Tier>(key >> 56); }
inline std::uint32_t KeyMap(std::uint64_t key) { return static_cast<std::uint32_t>((key >> 40) & 0xFFFFu); }
inline std::uint32_t KeyInstance(std::uint64_t key) { return static_cast<std::uint32_t>((key >> 32) & 0xFFu); }
inline std::uint32_t KeyZone(std::uint64_t key) { return static_cast<std::uint32_t>(key & 0xFFFFFFFFu); }

// The per-bot interior cache (planner, W1): probed at R + kProbeMarginYd; probed again once the bot moved more than
// kCacheMoveYd from where it was probed, after kCacheMs, or on another Map object (a teleport moves it past the
// margin). zone 0 = not interior (an edge, or a point not loaded).
constexpr float kProbeMarginYd = 30.0f;
constexpr float kCacheMoveYd = 30.0f;
constexpr std::uint32_t kCacheMs = 60000;
// W2 (race-hunt 1): the object grids the core would load around a due P1/P2 bot are loaded before the phase
// (Map::LoadGrid on the world thread), at most kPreloadGridsPerPass a pass; a bot whose grids are not all loaded then
// runs in P3. The core loads a square, not a circle (coder 2's review): Player::SetPosition and Player::Update call
// LoadMapCellsAround(GetGridActivationDistance()), and Cell::CalculateCellArea rounds the box out to whole cells. So
// the box's half side is the activation distance (at least kPreloadYd, Visibility.Distance.Continents 250) plus a
// cell plus a turn's move; up to 3 x 3 grids.
constexpr float kPreloadYd = 250.0f;
constexpr std::uint32_t kPreloadGridsPerPass = 2;
constexpr float kGridYd = 533.3333f;          // SIZE_OF_GRIDS
constexpr float kGridCellYd = kGridYd / 16.0f; // SIZE_OF_GRID_CELL
constexpr float kPreloadMoveYd = 20.0f;       // how far a turn may move the bot before the core loads around it
inline float PreloadHalfSide(float activationYd)
{
    return std::max(activationYd, kPreloadYd) + kGridCellYd + kPreloadMoveYd;
}
// The sample points along one axis: offsets -half + i * 2 half / steps, i = 0..steps. Both edges and steps under a
// grid's side, so every grid the box touches holds one (the grids split the box's span: an edge grid holds an edge, a
// middle one is wider than a step).
inline std::uint32_t PreloadSteps(float half)
{
    std::uint32_t const steps = static_cast<std::uint32_t>(std::ceil(2.0f * half / (kGridYd - 1.0f)));
    return steps ? steps : 1;
}

struct Interior
{
    bool valid = false;
    std::uint32_t mapId = 0;
    std::uint32_t instanceId = 0;
    float x = 0.0f;
    float y = 0.0f;
    std::uint32_t atMs = 0;
    std::uint32_t zone = 0;
};

inline bool NeedsProbe(Interior const& c, std::uint32_t mapId, std::uint32_t instanceId, float x, float y,
    std::uint32_t nowMs)
{
    if (!c.valid || c.mapId != mapId || c.instanceId != instanceId)
        return true;
    if (nowMs - c.atMs >= kCacheMs) // wrap-safe
        return true;
    float const dx = x - c.x, dy = y - c.y;
    return dx * dx + dy * dy > kCacheMoveYd * kCacheMoveYd;
}

// One pass's due world turns by batch, in turns: the expected factor of running them on `runners` (the plan's rule,
// P1 / runners + P2 / 2 + P3, P2 on at most 2 runners: one per continent) and the same with each tier's floor at its
// largest batch (a batch runs on one runner).
struct PassShape
{
    std::uint64_t p1 = 0, p2 = 0, p3 = 0;
    std::uint64_t p1Batches = 0, p2Batches = 0;
    std::uint64_t maxP1Batch = 0, maxP2Batch = 0;

    std::uint64_t Total() const { return p1 + p2 + p3; }
    // The parallel time in turns (as a double: P1 / runners is fractional).
    double PlanTime(unsigned runners) const
    {
        double const r = runners ? static_cast<double>(runners) : 1.0;
        double const r2 = std::min(r, 2.0);
        return static_cast<double>(p1) / r + static_cast<double>(p2) / r2 + static_cast<double>(p3);
    }
    double BalancedTime(unsigned runners) const
    {
        double const r = runners ? static_cast<double>(runners) : 1.0;
        double const r2 = std::min(r, 2.0);
        return std::max(static_cast<double>(p1) / r, static_cast<double>(maxP1Batch)) +
            std::max(static_cast<double>(p2) / r2, static_cast<double>(maxP2Batch)) + static_cast<double>(p3);
    }
};

// Distances (yd) of what a world turn writes, by whole yards up to kReachMaxYd; one bucket above for the rest.
constexpr std::uint32_t kReachMaxYd = 1000;

struct ReachHist
{
    std::vector<std::uint64_t> buckets = std::vector<std::uint64_t>(kReachMaxYd + 2, 0);
    std::uint64_t count = 0;
    float maxYd = 0.0f;

    void Add(float yd)
    {
        if (!(yd >= 0.0f))
            yd = 0.0f;
        std::uint32_t const b = yd >= static_cast<float>(kReachMaxYd + 1) ? kReachMaxYd + 1 :
            static_cast<std::uint32_t>(yd);
        ++buckets[b];
        ++count;
        maxYd = std::max(maxYd, yd);
    }
    // The bucket (yd, rounded up) at or below which `p` (0..1) of the counts lie; 0 with none.
    std::uint32_t Percentile(double p) const
    {
        if (!count)
            return 0;
        std::uint64_t const want = static_cast<std::uint64_t>(std::ceil(p * static_cast<double>(count) - 1e-9));
        std::uint64_t seen = 0;
        for (std::uint32_t b = 0; b < buckets.size(); ++b)
        {
            seen += buckets[b];
            if (seen >= want && seen)
                return std::min(b + 1, kReachMaxYd + 1); // the overflow bucket reads kReachMaxYd + 1, not + 2
        }
        return kReachMaxYd + 1;
    }
    void Clear()
    {
        std::fill(buckets.begin(), buckets.end(), 0);
        count = 0;
        maxYd = 0.0f;
    }
};

// BotManager.cpp. WorldTurnsMode: AiPlayerbot.ParallelWorldTurns as run (0 off, 1 audit). NoteTurnWrite: the reach
// probe, from a hook inside a world turn under the flag (a damage, a death, a cast's target): the distance from the
// turn's bot to the unit or point written, on its map; beyond R in a P1 turn it is a cross-batch write ("T5 unsafe:
// write beyond R (<kind>)"). Off a world turn, a no-op.
std::uint32_t WorldTurnsMode();
void NoteTurnWrite(char const* kind, std::uint32_t mapId, float x, float y);

// W2 (race-hunt 2), the core's OnTeleportRequest / OnTaxiRequest (host/WorldTurnPerfAdapter.h): false refuses the
// teleport or flight. In a world turn of a parallel phase, the turn's own bot's far teleport, near teleport past R (a P1
// turn) or into an unloaded grid, and any taxi, ask the bot's next turn to be serial instead (T4::DeferToSerialTurn:
// the action fails now and runs again there). In the audit they are counted (wouldAsk) and go ahead. Another player's
// teleport from a world turn is reported, not refused. Off a world turn: true.
bool AllowTeleport(::Player* player, std::uint32_t mapId, float x, float y);

// W2 (race-hunt 7, coder 2's review): a route search in a parallel phase holds the phase lock (TravelNode.cpp
// RouteSearchScope); these sum how long, for BOTPERF t5 (routeSearches=, routeHoldUs=, routeHoldMaxUs=), so the analyst
// sees whether route searches become the serialiser. Written by the runners, read and reset by the line.
struct RouteHold
{
    std::atomic<std::uint64_t> searches{0};
    std::atomic<std::uint64_t> us{0};
    std::atomic<std::uint64_t> maxUs{0};
    void Add(std::uint64_t held)
    {
        searches.fetch_add(1, std::memory_order_relaxed);
        us.fetch_add(held, std::memory_order_relaxed);
        std::uint64_t seen = maxUs.load(std::memory_order_relaxed);
        while (held > seen && !maxUs.compare_exchange_weak(seen, held, std::memory_order_relaxed))
        {
        }
    }
};
inline RouteHold& RouteHolds()
{
    static RouteHold holds; // T4: locked (atomics; a magic static, no body)
    return holds;
}

// W2b (planner's ruling on the near-teleport line): the moves a world turn makes with Player::Relocate, which skips the
// teleport hook: the knockback packet's jump point (PlayerbotAIPackets), the landing after a knockback or jump
// (PlayerbotAI::UpdateAI) and the jump action (MovementActions). Batch-safe while within the probe's 30 yd margin:
// count and max yd per source on BOTPERF t5 relocs=; the mode-2 gate is max <= 30.
enum class Reloc : std::uint8_t { Knockback, Landing, Jump, Count };

inline char const* RelocName(Reloc r)
{
    switch (r)
    {
        case Reloc::Knockback: return "knockback";
        case Reloc::Landing: return "landing";
        case Reloc::Jump: return "jump";
        default: return "?";
    }
}

struct RelocStats
{
    std::atomic<std::uint64_t> n[static_cast<int>(Reloc::Count)];
    std::atomic<std::uint32_t> maxDeciYd[static_cast<int>(Reloc::Count)]; // tenths of a yard

    void Add(Reloc r, float fromX, float fromY, float toX, float toY)
    {
        int const i = static_cast<int>(r);
        if (i < 0 || i >= static_cast<int>(Reloc::Count))
            return;
        float const yd = std::sqrt((toX - fromX) * (toX - fromX) + (toY - fromY) * (toY - fromY));
        std::uint32_t const deci = yd >= 400000000.0f || !(yd >= 0.0f) ? 4000000000u : static_cast<std::uint32_t>(yd * 10.0f);
        n[i].fetch_add(1, std::memory_order_relaxed);
        std::uint32_t seen = maxDeciYd[i].load(std::memory_order_relaxed);
        while (deci > seen && !maxDeciYd[i].compare_exchange_weak(seen, deci, std::memory_order_relaxed))
        {
        }
    }
};
inline RelocStats& Relocs()
{
    static RelocStats stats; // T4: locked (atomics; a magic static, no body)
    return stats;
}

// W2b: navmesh tile loads a world turn asked a serial turn for (mode 2) or would have (mode 1), for BOTPERF t5
// tileAsks= (WorldPosition::loadMapAndVMap).
inline std::atomic<std::uint64_t>& TileAsks()
{
    static std::atomic<std::uint64_t> asks{0}; // T4: locked (an atomic; a magic static, no body)
    return asks;
}

// W2b (coder 2's review): the world turn's navmesh tile state, the runner's own (runTurn clears it before and after
// each turn): 0 none, 1 asked (observe-only: loaded as before), 2 deferred (a world phase: the tile was not loaded, so
// this turn's paths may be short or failed). One ask per turn, and a deferred turn does not cache what it found.
inline std::uint8_t& TurnTileState()
{
    thread_local std::uint8_t state = 0;
    return state;
}

// True in a turn whose tile load was deferred: the path caches (TravelNode's start and end walk memos, the route
// verdict cache) skip their insert, so a tile-less failure is not replayed after the serial turn loads the tile.
inline bool TurnSkippedTile()
{
    return TurnTileState() == 2;
}
bool AllowTaxi(::Player* player);

} // namespace T5
} // namespace TortoiseBots
