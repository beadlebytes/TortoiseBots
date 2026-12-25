#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// Mounts below 40 besides the turtle (AiPlayerbot.LowLevelMountShare / LowLevelMountList).
// Which pool bot owns a listed mount, and which one, follows from the bot's guid only: no state, no RNG, the same
// after a restart. Pure, so tools/test_low_level_mount_policy.cpp can run it.
namespace LowLevelMountPolicy
{
    // From this level on the racial mount rule decides, so a listed mount is never picked.
    constexpr uint32_t EndLevel = 40;
    constexpr uint32_t DefaultShare = 0;
    constexpr char const* DefaultList =
        "8630:18,12303:18,12325:18,12326:18,12327:18,50072:18,50073:18,50400:18,81251:30,81252:30,81253:30";

    struct Entry
    {
        uint32_t itemId = 0;
        uint32_t minLevel = 0;
        uint32_t spellId = 0; // filled in by the caller from the mount tables
    };

    // "item:level,item:level"; spaces are fine. An entry that is not two whole numbers, or whose level is 0 or
    // not below EndLevel, is left out and counted in *bad.
    inline std::vector<Entry> ParseList(std::string const& text, uint32_t* bad = nullptr)
    {
        std::vector<Entry> entries;
        std::size_t pos = 0;
        while (pos <= text.size())
        {
            std::size_t end = text.find(',', pos);
            if (end == std::string::npos)
                end = text.size();
            uint32_t number[2] = {0, 0};
            uint32_t digits[2] = {0, 0};
            int part = 0;
            bool ok = true;
            bool any = false;
            for (std::size_t i = pos; i < end; ++i)
            {
                char const c = text[i];
                if (c == ' ' || c == '\t' || c == '"')
                    continue;
                any = true;
                if (c == ':' && part == 0)
                    part = 1;
                else if (c >= '0' && c <= '9' && digits[part] < 9)
                {
                    number[part] = number[part] * 10 + uint32_t(c - '0');
                    ++digits[part];
                }
                else
                    ok = false;
            }
            if (any)
            {
                if (ok && part == 1 && number[0] && number[1] && number[1] < EndLevel)
                {
                    Entry entry;
                    entry.itemId = number[0];
                    entry.minLevel = number[1];
                    entries.push_back(entry);
                }
                else if (bad)
                    ++*bad;
            }
            pos = end + 1;
        }
        return entries;
    }

    // splitmix64 finalizer; the salt keeps "has one" and "which one" independent of each other.
    inline uint32_t Mix(uint32_t guidLow, uint32_t salt)
    {
        uint64_t z = (uint64_t(salt) << 32 | guidLow) + 0x9E3779B97F4A7C15ULL;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return uint32_t((z ^ (z >> 31)) & 0xFFFFFFFFu);
    }

    // Raising the share adds bots and keeps the ones that were in it.
    inline bool InShare(uint32_t guidLow, uint32_t sharePct)
    {
        return Mix(guidLow, 1) % 100 < sharePct;
    }

    // The bot's own listed mount, or null: not in the share, too low for its mount, or level 40 and up. A bot too
    // low for its pick gets no other one, so its mount does not change as it levels.
    inline Entry const* PickFor(std::vector<Entry> const& entries, uint32_t guidLow, uint32_t level, uint32_t sharePct)
    {
        if (entries.empty() || level >= EndLevel || !InShare(guidLow, sharePct))
            return nullptr;
        Entry const& entry = entries[Mix(guidLow, 2) % entries.size()];
        return level >= entry.minLevel ? &entry : nullptr;
    }
}
