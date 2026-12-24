#pragma once

// The run tuning (runtime/RunTuning.h) from the live config, and each bot's tuning through the registry.
// RunTuningFromConfig: today's behaviour, the config's switches and lines over the constants' defaults. Built per call
// (field copies, no allocation), so `.reload config` takes effect as it always did. Not clamped: a config may set what a
// genome may not.

#include "playerbot/PlayerbotAIConfig.h"
#include "runtime/Cadence.h"
#include "runtime/RunTuning.h"
#include "runtime/RunTuningRegistry.h"

namespace TortoiseBots
{

// AiPlayerbot.DungeonRunTankHealBias (default 10, 0-30; RunTuning tankHealBias): read once at the first use
// (FindConfigEntries, then mangosd.conf), not a PlayerbotAIConfig member; a change needs a restart. A genome's
// tankHealBias overrides it for its run's bots.
inline std::uint32_t TankHealBiasFromConfig()
{
    static std::uint32_t const bias = []()
    {
        std::string value;
        for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries("DungeonRunTankHealBias"))
            if (entry.first == "AiPlayerbot.DungeonRunTankHealBias")
                value = entry.second;
        if (value.empty())
            value = sConfig.GetStringDefault("AiPlayerbot.DungeonRunTankHealBias", "10");
        int const read = value.empty() ? 10 : std::atoi(value.c_str());
        return std::uint32_t(read < 0 ? 0 : read > 30 ? 30 : read);
    }();
    return bias;
}

// AiPlayerbot.DungeonRunPatrolMode (R9c, RunTuning patrolMode, 0-kPatrolModeBuilt): read once at the first use
// (FindConfigEntries, then mangosd.conf), not a PlayerbotAIConfig member. Not set: the old
// AiPlayerbot.DungeonRunPatrolClear's 0/1 (modes 0 and 1). A genome's patrolMode overrides it for its run's bots.
inline std::uint32_t PatrolModeFromConfig()
{
    static std::uint32_t const mode = []()
    {
        std::string value;
        for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries("DungeonRunPatrolMode"))
            if (entry.first == "AiPlayerbot.DungeonRunPatrolMode")
                value = entry.second;
        if (value.empty())
            value = sConfig.GetStringDefault("AiPlayerbot.DungeonRunPatrolMode", "");
        if (value.empty())
            return std::uint32_t(sPlayerbotAIConfig.dungeonRunPatrolClear ? 1 : 0);
        int const read = std::atoi(value.c_str());
        return std::uint32_t(read < 0 ? 0 : read > int(kPatrolModeBuilt) ? kPatrolModeBuilt : read);
    }();
    return mode;
}

// AiPlayerbot.DungeonRunSummonerFirst and AiPlayerbot.DungeonRunEstimateSummons (H5, H2; default 0): read once at the
// first use (FindConfigEntries, then mangosd.conf), not PlayerbotAIConfig members. A genome's fields override them.
inline std::uint32_t RunTuningConfFlag(char const* key)
{
    std::string const full = std::string("AiPlayerbot.") + key;
    std::string value;
    for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries(key))
        if (entry.first == full)
            value = entry.second;
    if (value.empty())
        value = sConfig.GetStringDefault(full.c_str(), "0");
    return !value.empty() && std::atoi(value.c_str()) != 0 ? 1u : 0u;
}

inline std::uint32_t SummonerFirstFromConfig()
{
    static std::uint32_t const on = RunTuningConfFlag("DungeonRunSummonerFirst");
    return on;
}

inline std::uint32_t EstimateSummonsFromConfig()
{
    static std::uint32_t const on = RunTuningConfFlag("DungeonRunEstimateSummons");
    return on;
}

// AiPlayerbot.DungeonRunPullClockByHeadway (default 0): read once, as above. A genome's pullClockByHeadway overrides it.
inline std::uint32_t PullClockByHeadwayFromConfig()
{
    static std::uint32_t const on = RunTuningConfFlag("DungeonRunPullClockByHeadway");
    return on;
}

// AiPlayerbot.DungeonRunPatrolHoldNearPull (default 0): read once, as above. A genome's patrolHoldNearPull overrides it.
inline std::uint32_t PatrolHoldNearPullFromConfig()
{
    static std::uint32_t const on = RunTuningConfFlag("DungeonRunPatrolHoldNearPull");
    return on;
}

// AiPlayerbot.<key> as a number (default `def`), read once per key by the caller's static: FindConfigEntries, then
// mangosd.conf. Not a PlayerbotAIConfig member; a change needs a restart.
inline std::uint32_t RunTuningConfUInt(char const* key, std::uint32_t def)
{
    std::string const full = std::string("AiPlayerbot.") + key;
    std::string value;
    for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries(key))
        if (entry.first == full)
            value = entry.second;
    if (value.empty())
        value = sConfig.GetStringDefault(full.c_str(), std::to_string(def).c_str());
    long const v = std::atol(value.c_str());
    return v > 0 ? static_cast<std::uint32_t>(v) : 0u;
}

// R-cad C-1 and LOD: AiPlayerbot.CadenceCombatMs, CadenceRunMs, CadenceTravelMs, CadenceIdleMs, CadenceJitterPct,
// CadenceMidMs, CadenceFarMs (default 0 = today's cadence). Read at load and again on `.reload config` (BotHostAdapter,
// world thread); bot turns only read the atomics in Cadence.h. Logged at load and when a value changed.
inline void ReloadCadenceConf()
{
    TortoiseBots::Cadence::Tiers t;
    t.combatMs = RunTuningConfUInt("CadenceCombatMs", 0);
    t.runMs = RunTuningConfUInt("CadenceRunMs", 0);
    t.travelMs = RunTuningConfUInt("CadenceTravelMs", 0);
    t.idleMs = RunTuningConfUInt("CadenceIdleMs", 0);
    t.jitterPct = RunTuningConfUInt("CadenceJitterPct", 0);
    t.midMs = RunTuningConfUInt("CadenceMidMs", 0);
    t.farMs = RunTuningConfUInt("CadenceFarMs", 0);
    static std::atomic<bool> first{true};  // T4: locked (atomics only)
    bool const changed = TortoiseBots::Cadence::SetLive(t);
    if (first.exchange(false) || changed)
        sLog.outString("TortoiseBots: run switch AiPlayerbot.Cadence*: combat %u run %u travel %u idle %u ms, jitter %u%%, "
            "LOD mid %u far %u ms (R-cad C-1; 0 = today's cadence)", t.combatMs, t.runMs, t.travelMs, t.idleMs,
            t.jitterPct, t.midMs, t.farMs);
}

// The live tiers. Pool bots read these; a run's genome (cad* fields) overrides them for its members.
inline TortoiseBots::Cadence::Tiers CadenceFromConfig()
{
    static bool const loaded = (ReloadCadenceConf(), true);  // T4: read-only (magic static)
    (void)loaded;
    return TortoiseBots::Cadence::Live();
}

inline RunTuning RunTuningFromConfig()
{
    RunTuning t; // the constants' defaults
    t.peel = sPlayerbotAIConfig.dungeonRunPeel ? 1 : 0;
    t.pullBudgetMax = sPlayerbotAIConfig.dungeonRunPullBudgetMax;
    t.patrolMode = PatrolModeFromConfig();
    t.losPull = sPlayerbotAIConfig.dungeonRunLosPull ? 1 : 0;
    t.lightRest = sPlayerbotAIConfig.dungeonRunLightRest ? 1 : 0;
    t.rezHold = sPlayerbotAIConfig.dungeonRunRezHold ? 1 : 0;
    t.pullPlanChat = sPlayerbotAIConfig.dungeonRunPullPlanChat ? 1 : 0;
    t.avoidAoePredict = sPlayerbotAIConfig.avoidAoePredict ? 1 : 0;
    t.avoidAoePartySide = sPlayerbotAIConfig.avoidAoePartySide ? 1 : 0;
    t.dpsHealerCasterFirst = sPlayerbotAIConfig.dpsHealerCasterFirst ? 1 : 0;
    t.protSealBalance = sPlayerbotAIConfig.protPaladinSealBalance ? 1 : 0;
    t.protSealLightHealthPct = sPlayerbotAIConfig.protPaladinSealLightHealthPct;
    t.protSealWisdomManaPct = sPlayerbotAIConfig.protPaladinSealWisdomManaPct;
    t.protSealWisdomEmergencyPct = sPlayerbotAIConfig.protPaladinSealWisdomEmergencyPct;
    t.paladinJudgementCrusader = sPlayerbotAIConfig.paladinJudgementCrusader ? 1 : 0;
    t.paladinBlessingOwners = sPlayerbotAIConfig.paladinBlessingOwners ? 1 : 0;
    t.tankHealBias = TankHealBiasFromConfig();
    t.summonerFirst = SummonerFirstFromConfig();
    t.estimateSummons = EstimateSummonsFromConfig();
    t.pullClockByHeadway = PullClockByHeadwayFromConfig();
    t.patrolHoldNearPull = PatrolHoldNearPullFromConfig();
    TortoiseBots::Cadence::Tiers const cad = CadenceFromConfig();
    t.cadCombatMs = cad.combatMs;
    t.cadRunMs = cad.runMs;
    t.cadTravelMs = cad.travelMs;
    t.cadIdleMs = cad.idleMs;
    t.cadJitterPct = cad.jitterPct;
    t.cadMidMs = cad.midMs;
    t.cadFarMs = cad.farMs;
    return t;
}

// A bot's tuning: its genome run's while bound to one, else the config's. Any thread (the bot think threads).
inline RunTuning RunTuningFor(std::uint64_t botRaw)
{
    if (std::shared_ptr<const RunTuning> const bound = RunTuningRegistry::Find(botRaw))
        return *bound;
    return RunTuningFromConfig();
}

} // namespace TortoiseBots
