#pragma once

// The run tuning (runtime/RunTuning.h) from the live config, and each bot's tuning through the registry.
// RunTuningFromConfig: today's behaviour, the config's switches and lines over the constants' defaults. Built per call
// (field copies, no allocation), so `.reload config` takes effect as it always did. Not clamped: a config may set what a
// genome may not.

#include "playerbot/PlayerbotAIConfig.h"
#include "runtime/RunTuning.h"
#include "runtime/RunTuningRegistry.h"

namespace TortoiseBots
{

inline RunTuning RunTuningFromConfig()
{
    RunTuning t; // the constants' defaults
    t.peel = sPlayerbotAIConfig.dungeonRunPeel ? 1 : 0;
    t.pullBudgetMax = sPlayerbotAIConfig.dungeonRunPullBudgetMax;
    t.patrolClear = sPlayerbotAIConfig.dungeonRunPatrolClear ? 1 : 0;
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
