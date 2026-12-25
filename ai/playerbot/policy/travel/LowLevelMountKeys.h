#pragma once

// The AiPlayerbot.LowLevelMount* keys (Share, List) live next to the mount rules in MountValues.cpp. The host adapter
// reads them again here, on the world thread, at the first tick and after .reload config; it logs one line when a
// value changed.
namespace ai
{
    void ReloadLowLevelMountKeys();
}
