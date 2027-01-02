#pragma once
// AiPlayerbot.CutCastEndsWait: a bot sleeps for the length of the cast it began. When the server breaks the cast off (a
// Kick, a target that is gone) nothing ended that sleep, and the bot stood idle for the rest of it.
//
// The server's message comes from inside Spell::cancel, with the cut spell still in its slot, so it only leaves a note.
// The bot's next update decides, before it counts its wait down. Plain C++ (tools/test_cut_cast_wait.cpp).
#include <atomic>
#include <cstdint>

namespace ai {
namespace CutCastWait {

// 0 = off, 1 = every bot, 2 = bots whose id / 2 is even, so it crosses CasterStopsInRange 2, 3 = the
// others. Live, read from any bot thread.
inline std::atomic<std::uint32_t>& Mode()
{
    static std::atomic<std::uint32_t> mode{0};
    return mode;
}
inline std::uint32_t ClampMode(std::uint32_t mode) { return mode > 3 ? 3 : mode; }
inline bool AppliesTo(std::uint32_t mode, std::uint32_t botId) { return mode == 1 || (mode > 1 && (botId / 2) % 2 == mode - 2); }

// The cast the bot's wait belongs to. Only the bot's own thread of the moment touches it.
class Note
{
public:
    // The core accepted a cast; gcdStartMs: when it started the bot's global cooldown, 0 = it started none.
    void Begin(std::uint32_t spell, std::uint32_t gcdStartMs)
    {
        m_spell = spell;
        m_gcdStartMs = gcdStartMs;
        m_cut = false;
    }
    // The bot does something else from here on: its wait is no longer the cast's.
    void Forget() { Begin(0, 0); }

    // The server broke this spell off. waitMs: the bot's wait as it stands.
    void Cut(std::uint32_t spell, std::uint32_t waitMs)
    {
        if (!spell || spell != m_spell)
            return;
        m_cut = true;
        m_waitMs = waitMs;
    }
    bool IsCut() const { return m_cut; }

    // The next update, once: may the wait end? Not while a cast runs, and not when something set another wait meanwhile.
    bool Take(std::uint32_t waitMs, bool casting, std::uint32_t& gcdStartMs)
    {
        bool const end = m_cut && !casting && waitMs == m_waitMs;
        gcdStartMs = end ? m_gcdStartMs : 0;
        Forget();
        return end;
    }

private:
    std::uint32_t m_spell = 0;
    std::uint32_t m_gcdStartMs = 0;
    std::uint32_t m_waitMs = 0;
    bool m_cut = false;
};

} // namespace CutCastWait
} // namespace ai
