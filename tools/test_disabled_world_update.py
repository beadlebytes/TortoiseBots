"""Exercise the actual world-update hook with stand-in service counters (#508).

Compile only the production OnUpdate definition, avoiding a live server or DB.
The fixture checks the disabled path and the enabled service order; it does not
reimplement the hook's control flow. Requires g++ (skipped when unavailable).
"""
import pathlib
import shutil
import subprocess
import tempfile
import unittest


class DisabledWorldUpdateTest(unittest.TestCase):
    @unittest.skipUnless(shutil.which("g++"), "g++ unavailable")
    def test_disabled_hook_is_inert_and_enabled_hook_still_ticks_services(self):
        root = pathlib.Path(__file__).resolve().parents[1]
        source = (root / "host/BotHostAdapter.cpp").read_text()
        start = source.index("void BotHostAdapter::OnUpdate(uint32 diff)")
        end = source.index("void BotHostAdapter::OnShutdown()", start)
        hook = source[start:end]
        # The lines the hook logs about itself are not tested here: the minute lines before the services, and the
        # "BOTPERF host" line after them.
        logs = hook.index('    // C0a "BOTPERF slow": diff is the last')
        services = hook.index("    // Initialization stops before service configuration", logs)
        report = hook.index("    // \"BOTPERF host\": the tick's total", services)
        self.assertNotRegex(hook[logs:services] + hook[report:], r"(\.|::|->)Update\w*\(|BotCommands::")
        hook = hook[:logs] + hook[services:report] + "    (void)hostStartUs;\n}\n"
        fixture = r'''
#include <atomic>
#include <cassert>
#include <cstdint>
#include <vector>
#include "HOST_PERF"
using uint32 = uint32_t;
// A `.reload config` (OnAfterConfigLoad) marks the run leader's keys due; the tick reads them again.
struct { bool enabled = false; unsigned reloads = 0; bool ReloadDungeonRunKeys() { ++reloads; return enabled; } } sPlayerbotAIConfig;
// The other keys a reload marks due, one count for each function that reads some of them.
std::vector<char> keyReads;
namespace ai {
void TravelJumpReloadConfig() { keyReads.push_back('a'); }
void JumpSearchReloadConfig() { keyReads.push_back('b'); }
void JumpShowReloadConfig() { keyReads.push_back('c'); }
void JumpRunReloadConfig() { keyReads.push_back('d'); }
void WalkPathReloadConfig() { keyReads.push_back('e'); }
void IdleHopReloadConfig() { keyReads.push_back('f'); }
void ReloadLowLevelMountKeys() { keyReads.push_back('j'); }
}
namespace TortoiseBots {
void ReloadTurnCapKeys() { keyReads.push_back('g'); }
void ReloadTravelRoadKeys() { keyReads.push_back('h'); }
void ReloadCadenceConf() { keyReads.push_back('i'); }
struct PassingBuffsService {
    static PassingBuffsService& Instance() { static PassingBuffsService service; return service; }
    void ReloadConfig() { keyReads.push_back('k'); }
};
std::atomic<bool> s_dungeonRunKeysDue{false};
std::atomic<bool> s_travelJumpKeysDue{false};
std::atomic<bool> s_turnCapKeysDue{false};
// The dashboard's live stream keys use the same reload path.
std::atomic<bool> s_realtimeKeysDue{false};
std::vector<unsigned> calls;
template<unsigned Id> struct Service {
    static Service& Instance() { static Service service; return service; }
    void Update(uint32 diff) { assert(diff == 50); calls.push_back(Id); }
    void OnWorldUpdate(uint32 diff) { Update(diff); }
    void ReloadRealtimeKeys() {}
    static uint64_t DrainQueuedCommands() { calls.push_back(Id); return 7; }
    static void DrainDeferredPackets(uint64_t limit, bool endOfTick) { assert(limit == 7 && endOfTick); calls.push_back(Id); }
    static void MarkWorldThread() {}
};
using BotActivityLeaseManager = Service<1>;
using BotManager = Service<2>;
using PlayerConvenience = Service<3>;
using RandomBotService = Service<4>;
using HireProvisionService = Service<5>;
using HireLifecycle = Service<6>;
using AhMarketService = Service<7>;
using AhBotService = Service<19>;
using BattlegroundQueueService = Service<8>;
using ObservabilityEmitter = Service<9>;
using BotChatAdapter = Service<10>;
using BotPacketAdapter = Service<11>;
// The opt-in run trace: one atomic load per tick while no run is active.
using RunTraceService = Service<13>;
// `.bot why`: the trace timeout, a traced bot leaving the world.
using WhyTraceService = Service<18>;
// `.bot make`, when an order runs.
using BotOrderService = Service<21>;
// Decision capture: reaps the segment writers a finished capture left.
struct DecisionCaptureService {
    static DecisionCaptureService& Instance() { static DecisionCaptureService service; return service; }
    void Update() { calls.push_back(17); }
};
// Guild orders: the per-tick order update (give-up clock, progress, group gate).
namespace GuildOrders { inline void Update(uint32 diff) { assert(diff == 50); calls.push_back(15); } }
// Issue #884: the remote commander's binding sweep.
namespace BotCommands { inline void UpdateRemoteCommanders(uint32 diff) { assert(diff == 50); calls.push_back(12); } inline void UpdateObservedRaids(uint32 diff) { assert(diff == 50); calls.push_back(16); } inline void UpdateWalkTest(uint32 diff) { assert(diff == 50); calls.push_back(20); } inline void CleanupRunGivenItemsTick() { calls.push_back(14); } }
struct BotHostAdapter { uint32 m_ticks = 0; void OnUpdate(uint32 diff); };
'''
        fixture = fixture.replace('HOST_PERF', (root / 'runtime/HostPerf.h').as_posix())
        fixture += hook + r'''
}
int main() {
    using namespace TortoiseBots;
    BotHostAdapter adapter;
    // More than two 60 s recovery / four 30 s reporting windows.
    // Disabled: only the queued-command drain (#833) runs, every tick, so
    // player commands never execute off the world thread, and the run trace,
    // so a running trace ends ("disabled"); other services stay inert.
    // The run trace (13) and the bot why trace (18) are ticked too, so neither
    // can outlive the AI.
    for (unsigned i = 0; i < 2500; ++i) adapter.OnUpdate(50);
    assert(calls.size() == 10000);
    for (size_t i = 0; i < calls.size(); i += 4)
        assert(calls[i] == 10 && calls[i + 1] == 13 && calls[i + 2] == 17 && calls[i + 3] == 18);
    assert(adapter.m_ticks == 0);
    calls.clear();
    sPlayerbotAIConfig.enabled = true;
    // Enabled: lease expiry, then the commands (#846: they run the deferred
    // bot items queued ahead of each), then the rest of the deferred items
    // up to the bound the command drain returned, then the services (the
    // remote commander sweep, 12, right after the bot update; the observed-raid sampler, 16, after it; the walk test, 20, and the bot order, 21, after the pool; the run trace, 13, then the decision capture, 17, last).
    adapter.OnUpdate(50);
    assert((calls == std::vector<unsigned>{1,10,11,2,12,16,3,4,20,21,5,6,15,7,19,8,9,14,13,18,17}));
    assert(adapter.m_ticks == 1);
    sPlayerbotAIConfig.enabled = false;
    adapter.OnUpdate(50);
    assert((calls == std::vector<unsigned>{1,10,11,2,12,16,3,4,20,21,5,6,15,7,19,8,9,14,13,18,17,10,13,17,18}));
    assert(adapter.m_ticks == 1);
    // A config reload: the run leader's keys are read again once, on the next tick, enabled or not.
    assert(sPlayerbotAIConfig.reloads == 0);
    s_dungeonRunKeysDue.store(true);
    adapter.OnUpdate(50);
    adapter.OnUpdate(50);
    assert(sPlayerbotAIConfig.reloads == 1 && !s_dungeonRunKeysDue.load());
    // The travel jump keys and the turn cap keys too, each function once.
    assert(keyReads.empty());
    s_travelJumpKeysDue.store(true);
    s_turnCapKeysDue.store(true);
    adapter.OnUpdate(50);
    adapter.OnUpdate(50);
    assert((keyReads == std::vector<char>{'a','b','c','d','e','f','g','h','i','k','j'}));
}
'''
        with tempfile.TemporaryDirectory(prefix="disabled-world-update-") as folder:
            source_path = pathlib.Path(folder) / "test.cpp"
            binary_path = pathlib.Path(folder) / "test"
            source_path.write_text(fixture)
            subprocess.run(["g++", "-std=c++17", "-Wall", "-Wextra", "-Werror",
                            str(source_path), "-o", str(binary_path)], check=True)
            subprocess.run([str(binary_path)], check=True)


if __name__ == "__main__":
    unittest.main()
