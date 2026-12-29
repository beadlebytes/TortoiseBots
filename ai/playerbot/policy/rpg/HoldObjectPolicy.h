#pragma once

// Objects whose spell holds their user: at the Darkmoon Faire the consoles of the toy tanks root whoever uses them for five
// minutes. A player drives a tank meanwhile; a bot only stood there. AiPlayerbot.RpgSkipHoldSec: bots leave an object alone
// when its spell holds the user for that many seconds or more, unless a real player orders it. 0 = off.
// The game's side is in ../../HoldObject.h. Tested in tools/test_hold_object.cpp.

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>

namespace ai
{
namespace HoldObject
{
    // AiPlayerbot.RpgSkipHoldSec, 0 = off.
    inline std::uint32_t ClampSec(std::uint32_t sec) { return std::min<std::uint32_t>(sec, 3600); }
    inline std::atomic<std::uint32_t>& LimitSec()
    {
        static std::atomic<std::uint32_t> sec{0}; // T4: locked (atomic)
        return sec;
    }

    struct Hold
    {
        std::uint32_t spell = 0; // 0 = nothing holds the user
        std::int32_t ms = 0;     // below 0 = no end
    };

    inline Hold Longer(Hold a, Hold b)
    {
        if (!a.spell || !b.spell)
            return a.spell ? a : b;
        return a.ms < 0 || (b.ms >= 0 && a.ms >= b.ms) ? a : b;
    }

    inline bool TooLong(Hold hold, std::uint32_t limitSec)
    {
        return limitSec && hold.spell && (hold.ms < 0 || static_cast<std::uint32_t>(hold.ms) >= limitSec * 1000u);
    }

    // What the "used" line reports: with the setting off, holds of a minute or more.
    inline std::uint32_t ReportSec(std::uint32_t limitSec) { return limitSec ? limitSec : 60; }

    inline int Seconds(std::int32_t ms) { return ms < 0 ? -1 : ms / 1000; } // for the log, -1 = no end

    // Where the object was left alone, or used: "cast" is a spell on it (its lock, or a cast order), "item" an item on it.
    enum class From : std::uint8_t { Choose, Trigger, Use, Loot, Cast, Item, Count };
    inline char const* Name(From from)
    {
        static char const* const names[] = { "choose", "trigger", "use", "loot", "cast", "item" };
        static_assert(sizeof(names) / sizeof(names[0]) == static_cast<std::size_t>(From::Count), "a name for each place");
        return from < From::Count ? names[static_cast<std::uint8_t>(from)] : "?";
    }

    // One line a minute for an object entry and a place, so that a frequent "choose" cannot hide a "use".
    // Bot turns run on several threads: the list has its own lock, taken only for an object that is left alone.
    class LineGate
    {
    public:
        bool Due(std::uint32_t entry, From from, std::uint32_t nowMs)
        {
            std::lock_guard<std::mutex> guard(m_lock);
            auto const added = m_last.emplace(std::uint64_t(entry) << 8 | static_cast<std::uint8_t>(from), nowMs);
            if (!added.second && nowMs - added.first->second < 60000)
                return false;
            added.first->second = nowMs;
            return true;
        }

    private:
        std::mutex m_lock;
        std::unordered_map<std::uint64_t, std::uint32_t> m_last;
    };

    inline LineGate& Lines()
    {
        static LineGate gate; // T4: locked (its own mutex)
        return gate;
    }
}
}
