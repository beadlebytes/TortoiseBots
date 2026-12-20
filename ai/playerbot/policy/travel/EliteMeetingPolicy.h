#pragma once

#include <cstdint>

namespace ai
{
    // The roaming elites a solo pool bot is meeting, for the EliteAvoid rows in bot_events.csv: each kind of row is
    // written once per meeting. A meeting ends when the elite was not seen in range for ELITE_MEETING_END_MS.
    constexpr std::uint32_t ELITE_MEETING_END_MS = 10000;

    enum class EliteMeetingRow : std::uint8_t
    {
        Seen = 1,   // the elite came into the start range
        Moved = 2,  // the bot stepped away
        Failed = 4, // it tried and found no way
        OnBot = 8   // the elite attacks the bot or its pet
    };

    inline char const* EliteMeetingRowName(EliteMeetingRow row)
    {
        switch (row)
        {
            case EliteMeetingRow::Seen: return "seen";
            case EliteMeetingRow::Moved: return "moved";
            case EliteMeetingRow::Failed: return "failed";
            case EliteMeetingRow::OnBot: return "onbot";
        }
        return "?";
    }

    class EliteMeetings
    {
    public:
        // The elite is in range now. True: this row was not written yet in this meeting. A full table drops the
        // meeting seen longest ago.
        bool Note(std::uint64_t elite, EliteMeetingRow row, std::uint32_t nowMs)
        {
            Meeting* slot = nullptr;
            for (Meeting& m : meetings)
                if (m.elite == elite)
                    slot = &m;
            if (!slot)
            {
                slot = &meetings[0];
                for (Meeting& m : meetings)
                {
                    if (!m.elite)
                    {
                        slot = &m;
                        break;
                    }
                    if (nowMs - m.lastMs > nowMs - slot->lastMs)
                        slot = &m;
                }
                *slot = Meeting{elite, nowMs, 0};
            }
            else if (nowMs - slot->lastMs > ELITE_MEETING_END_MS)
                slot->rows = 0;
            slot->lastMs = nowMs;
            std::uint8_t const bit = static_cast<std::uint8_t>(row);
            if (slot->rows & bit)
                return false;
            slot->rows = static_cast<std::uint8_t>(slot->rows | bit);
            return true;
        }

    private:
        struct Meeting
        {
            std::uint64_t elite = 0;
            std::uint32_t lastMs = 0;
            std::uint8_t rows = 0;
        };
        Meeting meetings[4];
    };
}
