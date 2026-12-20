#pragma once
#include <cstdint>

// A grouped bot that is not the leader refuses to loot a corpse with a hostile within 10 yd of it, or to gather a node
// with a hostile within 30 yd (AddLootAction.cpp). With AiPlayerbot.LootBlockerNeedsSight 1 a hostile only blocks when
// it can see the object: the ray runs from the mob's eyes to kBlockerSightHeight above the object, about the chest of a
// bot standing at it (a ray to the object's own point could end inside the rock a vein sits in, and hide every mob).
// Core-free so the standalone policy test can include it.

namespace ai
{
    constexpr float kBlockerSightHeight = 2.0f;

    // The skipped-blocker log line: the first kBlockerSkipLogFirst skips, then every kBlockerSkipLogEvery-th, so a bot
    // standing at a node with a mob behind a wall (re-checked every few ticks) cannot flood the log. n counts from 1.
    constexpr uint64_t kBlockerSkipLogFirst = 50;
    constexpr uint64_t kBlockerSkipLogEvery = 100;

    inline bool BlockerSkipLogged(uint64_t n)
    {
        return n >= 1 && (n <= kBlockerSkipLogFirst || n % kBlockerSkipLogEvery == 0);
    }
}
