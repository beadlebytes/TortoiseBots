#pragma once

// Auto-resume of known-safe run pauses (AiPlayerbot.DungeonRunAutoResume, default 0; planner Track T3 pick
// 2026-12-18 from the analyst's pause-reasons-2026-12-18.md, 50 pauses of R92 and R100). Server-owned runs only.
//
// - A bot that was dead, on a taxi or teleporting when an order went out ("refused: lead-unavailable: The lead bot
//   is dead, on a taxi or teleporting", "refused: unavailable: That bot is dead, on a taxi or teleporting", "loot
//   failed: unavailable: The bot died, left the map or is teleporting"): a transient state, so the resume is
//   conditional, not timed. It resumes once every bot of the party is alive, in the world, on the plan's map and not
//   teleporting or on a taxi, waiting at most kWaitBotMs. A dead bot is left to the rez path.
// - A loot or open that failed on the object ("loot failed: failed: The opening cast failed", "open failed: failed:
//   The object showed no change"): one retry after kRetryMs, once a step. Failing again stays paused (2 of 3 paused
//   again last night, so no loop). Never a skip: a skip changes the route and would bias the scores.
// - The party did not gather within 30 s before a pull (planner 2026-12-18, R105: 45 such pauses; group 39 sat in
//   one 25 min): resumed only once every bot is gathered, read live (alive, in the world, on the plan's map, not
//   teleporting or on a taxi, within the run's gather range of the lead bot), waiting at most kWaitBotMs; never on
//   the clock alone. Past the wait, with DungeonRunWalkStuckRescue on (training; planner, WOW Desktop's ask), the
//   farthest bot is summoned to the lead bot and the run resumed, if that bot is alive, out of combat, on the lead's
//   map and copy and not teleporting (Act::Summon, "summoned <bot> from <N> yd": the driver counts it a rescue).
//   The waits and the summons share the kMaxPerRun. A regroup's gather ("regroup: the party did not gather") stays
//   manual.
// - Every other pause stays paused (lead stuck, regroup, pack not cleared, off the plan's map, boss no fight): a
//   signal for a person or the plan.
// At most kMaxPerRun auto-resumes a run; past that, a pause of a safe kind stays paused and says so once.
//
// Plain standard library, so tools/test_run_auto_resume_policy.cpp exercises it on its own.

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>

namespace TortoiseBots {
namespace RunAutoResume {

constexpr std::uint32_t kMaxPerRun = 2;
constexpr std::uint32_t kWaitBotMs = 90000;
constexpr std::uint32_t kRetryMs = 15000;
constexpr std::size_t kNoStep = static_cast<std::size_t>(-1);

enum class Kind : std::uint8_t { None, BotUnavailable, RetryOnce, Gather };

inline Kind Classify(const std::string& note)
{
    if (note.find("refused: lead-unavailable: The lead bot is dead, on a taxi or teleporting") != std::string::npos ||
        note.find("refused: unavailable: That bot is dead, on a taxi or teleporting") != std::string::npos ||
        note.find("loot failed: unavailable: The bot died, left the map or is teleporting") != std::string::npos ||
        // R105: the open order's form of the same refusal (4 pauses).
        note.find("open failed: unavailable: The bot died, left the map or is teleporting") != std::string::npos)
        return Kind::BotUnavailable;
    if (note.rfind("loot failed: failed: The opening cast failed", 0) == 0 ||
        note.rfind("open failed: failed: The object showed no change", 0) == 0)
        return Kind::RetryOnce;
    if (note.rfind("the party did not gather within", 0) == 0)
        return Kind::Gather;
    return Kind::None;
}

inline const char* KindName(Kind k)
{
    switch (k)
    {
        case Kind::BotUnavailable: return "a bot was dead, on a taxi or teleporting";
        case Kind::RetryOnce:      return "the loot or open failed on the object: one retry";
        case Kind::Gather:         return "the party did not gather";
        case Kind::None:           break;
    }
    return "none";
}

// Per run (Commander.cpp DungeonRunSlot): a fresh run starts with a fresh State.
struct State
{
    bool watching = false;          // a pause is being watched
    std::size_t step = kNoStep;     // the watched pause's step
    std::string note;               // the watched pause's note
    Kind kind = Kind::None;
    std::uint32_t pausedMs = 0;
    bool settled = false;           // the watched pause is decided (resumed, given up or not ours)
    std::uint32_t resumes = 0;
    std::size_t retriedStep = kNoStep; // the step whose one retry is used
};

struct Facts
{
    bool paused = false;
    std::size_t step = kNoStep;
    std::string note;
    bool partyReady = false; // every bot alive, in the world, on the plan's map, not teleporting, not on a taxi
    // Gather: partyReady and every bot within the run's gather range of the lead bot (kGatherYd, kStragglerDzYd up
    // or down), read live; farBot/farYd: the farthest bot, for the line.
    bool partyGathered = false;
    std::string farBot;
    float farYd = 0.0f;
    bool summonOn = false;       // AiPlayerbot.DungeonRunWalkStuckRescue
    bool farSummonable = false;  // the farthest bot: alive, out of combat, on the lead's map and copy, not teleporting
};

enum class Act : std::uint8_t { None, Resume, GiveUp, Summon };

// One tick of a server-owned run with the switch on. Resume: the glue resumes the run (DungeonRun::ResumeChecked) and
// logs "auto resume: <why>"; Summon: the glue teleports f.farBot to the lead bot first, then resumes the same way;
// GiveUp: it logs "auto resume: <why>" once and the run stays paused.
inline Act Tick(State& s, const Facts& f, std::uint32_t dt, std::string& why)
{
    if (!f.paused)
    {
        s.watching = false;
        return Act::None;
    }
    if (!s.watching || f.step != s.step || f.note != s.note)
    {
        s.watching = true;
        s.step = f.step;
        s.note = f.note;
        s.kind = Classify(f.note);
        s.pausedMs = 0;
        s.settled = s.kind == Kind::None;
        if (s.settled)
            return Act::None;
        if (s.resumes >= kMaxPerRun)
        {
            s.settled = true;
            why = std::string("not resumed: ") + KindName(s.kind) + ", but the run had its " +
                std::to_string(kMaxPerRun) + " auto resumes";
            return Act::GiveUp;
        }
        if (s.kind == Kind::RetryOnce && s.retriedStep == f.step)
        {
            s.settled = true;
            why = "not resumed: the loot or open failed again after its one retry at step " +
                std::to_string(f.step + 1);
            return Act::GiveUp;
        }
    }
    if (s.settled)
        return Act::None;
    s.pausedMs += dt;
    if (s.kind == Kind::BotUnavailable)
    {
        if (f.partyReady)
        {
            s.settled = true;
            ++s.resumes;
            why = std::string(KindName(s.kind)) + ": every bot is up and on the plan's map after " +
                std::to_string(s.pausedMs / 1000) + " s";
            return Act::Resume;
        }
        if (s.pausedMs >= kWaitBotMs)
        {
            s.settled = true;
            why = std::string("not resumed: ") + KindName(s.kind) + ", and the party was not all up and on the plan's map "
                "within " + std::to_string(kWaitBotMs / 1000) + " s";
            return Act::GiveUp;
        }
        return Act::None;
    }
    if (s.kind == Kind::Gather)
    {
        if (f.partyReady && f.partyGathered)
        {
            s.settled = true;
            ++s.resumes;
            char yd[32];
            std::snprintf(yd, sizeof(yd), "%.1f", f.farYd);
            why = "gathered: " + (f.farBot.empty() ? std::string("every bot") : f.farBot) + " " + yd + " yd";
            return Act::Resume;
        }
        if (s.pausedMs >= kWaitBotMs)
        {
            s.settled = true;
            if (f.summonOn && f.farSummonable && !f.farBot.empty())
            {
                ++s.resumes;
                char yd[32];
                std::snprintf(yd, sizeof(yd), "%.1f", f.farYd);
                why = "summoned " + f.farBot + " from " + yd + " yd";
                return Act::Summon;
            }
            why = std::string("not resumed: ") + KindName(s.kind) + ", and it was not gathered within " +
                std::to_string(kWaitBotMs / 1000) + " s" + (!f.summonOn ? "" : !f.farSummonable ?
                " (the farthest bot could not be summoned: dead, in combat, off the map or teleporting)" : "");
            return Act::GiveUp;
        }
        return Act::None;
    }
    // RetryOnce
    if (s.pausedMs >= kRetryMs)
    {
        s.settled = true;
        ++s.resumes;
        s.retriedStep = f.step;
        why = std::string(KindName(s.kind)) + " after " + std::to_string(kRetryMs / 1000) + " s";
        return Act::Resume;
    }
    return Act::None;
}

// The parenthesis of the glue's "resumed by auto (...)": the gather's own reading (planner: "resumed by auto
// (gathered: <bot> <N> yd)"), else the kind.
inline std::string ResumedTag(Kind k, const std::string& why)
{
    return k == Kind::Gather ? why : std::string(KindName(k));
}

// A wait in progress: a pause of a safe kind, watched and not yet decided. The run line then ends with Marker
// (planner 2026-12-18: the training driver cuts a run paused 5 min with no auto resume pending, by this text).
inline bool Pending(const State& s)
{
    return s.watching && !s.settled && s.kind != Kind::None;
}

inline const char* KindCode(Kind k)
{
    switch (k)
    {
        case Kind::BotUnavailable: return "bot-unavailable";
        case Kind::RetryOnce:      return "retry";
        case Kind::Gather:         return "gather";
        case Kind::None:           break;
    }
    return "none";
}

// "auto resume pending (<kind>, <N>s left)", or empty when none is pending.
inline std::string Marker(const State& s)
{
    if (!Pending(s))
        return std::string();
    std::uint32_t const wait = s.kind == Kind::RetryOnce ? kRetryMs : kWaitBotMs;
    std::uint32_t const leftMs = s.pausedMs >= wait ? 0 : wait - s.pausedMs;
    return std::string("auto resume pending (") + KindCode(s.kind) + ", " + std::to_string((leftMs + 999) / 1000) +
        "s left)";
}

// The glue's resume was refused (DungeonRun::ResumeChecked): the resume does not count and the pause stays.
inline void ResumeRefused(State& s)
{
    if (s.resumes)
        --s.resumes;
    if (s.kind == Kind::RetryOnce && s.retriedStep == s.step)
        s.retriedStep = kNoStep;
}

} // namespace RunAutoResume
} // namespace TortoiseBots
