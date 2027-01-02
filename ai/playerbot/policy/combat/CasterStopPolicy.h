#pragma once
// AiPlayerbot.CasterStopsInRange: a caster that runs towards its target with "reach spell" stops at its next turn once
// it stands in range and in sight, also when nothing asks for "reach spell" any more. That walk is a core chase: it goes on for as long
// as the target comes closer, and a moving bot may not start a spell with a cast time.
//
// Plain C++ (tools/test_caster_stop.cpp). The module's side: MovementAction::StopCasterInRange.
#include <atomic>
#include <cstdint>

namespace ai {
namespace CasterStop {

// 0 = off, 1 = every bot, 2 = bots with an even id, to compare both halves in the same hour, 3 = the odd
// ones. Live, read from any bot thread.
inline std::atomic<std::uint32_t>& Mode()
{
    static std::atomic<std::uint32_t> mode{0};
    return mode;
}
inline std::uint32_t ClampMode(std::uint32_t mode) { return mode > 3 ? 3 : mode; }
inline bool AppliesTo(std::uint32_t mode, std::uint32_t botId) { return mode == 1 || (mode > 1 && botId % 2 == mode - 2); }

// The newest core chase the module gave the bot, emptied by the stop. Every new one of the module overwrites it; the
// core's own chases (a charmed player) do not.
struct Chase
{
    void const* generator = nullptr; // compared, never followed
    std::uint64_t target = 0;
    float range = 0.0f; // the casting range its action stops for; 0 = the action wants something else, such as melee

    bool Runs(void const* current, std::uint64_t currentTarget) const
    {
        return range > 0.0f && generator && generator == current && target && target == currentTarget;
    }
};

} // namespace CasterStop
} // namespace ai
