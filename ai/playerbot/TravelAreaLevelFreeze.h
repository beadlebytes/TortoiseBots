#pragma once

namespace ai
{
// Fill TravelMgr's area level cache for every area id, then make
// TravelMgr::GetAreaLevel read-only (a miss no longer inserts). World thread,
// once, before any thread other than the world thread may call GetAreaLevel:
// BotManager calls it before it starts the think pool (runtime/ThinkPool.h).
// The cache is a std::unordered_map filled lazily; an insert from one thread
// while another reads it is undefined behaviour.
void FreezeTravelAreaLevels();
}
