#pragma once

// When a walk of the walk test counts as stuck. Two sets of rules (Dec 30, 2026):
//  - the old ones (OldClocks): no 3 yd in 20 s, no nearer the goal in a straight line, out of time by the straight line.
//    They call a bot stuck that waits for a lift, or takes a long but right way round.
//  - the new ones (PlanClocks): measured along what is left of the bot's own plan, and a wait at a lift doesn't count for
//    one round trip of that lift. Only with "stoprules=plan" on ".bot walktest start"; the old ones are then only noted.
//
// Pure: no core includes. Test: tools/test_walktest_stop_policy.cpp.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace TortoiseBots
{
namespace WalkTestStop
{

enum class Rule : uint8_t
{
    None,
    Still,      // stood in one place
    NoNearer,   // moves, but comes no nearer
    Time,       // out of time
    Lift,       // waited longer at a lift than it takes to come round (new rules only)
};

inline char const* RuleName(Rule rule)
{
    switch (rule)
    {
        case Rule::None: return "-";
        case Rule::Still: return "still";
        case Rule::NoNearer: return "nonearer";
        case Rule::Time: return "time";
        case Rule::Lift: return "lift";
    }
    return "-";
}

constexpr float kMovedYards = 3.0f;        // less than this in kStuckMs is "stuck"
constexpr uint32_t kStuckMs = 20000;
constexpr float kProgressYards = 10.0f;    // nearer by this much is progress

inline float Flat(float dx, float dy) { return std::sqrt(dx * dx + dy * dy); }

inline bool OutOfTime(uint32_t now, uint32_t startedMs, uint32_t allowedMs, uint32_t settleMs)
{
    return now - startedMs > allowedMs + settleMs;
}

// The old rules. Looked at about once a second.
struct OldClocks
{
    float markX = 0, markY = 0;  // place at the last progress mark
    uint32_t markMs = 0;
    float bestLeft = 0;          // closest it has been to the goal (flat)
    uint32_t bestMs = 0;         // when that was; 0 = take the next sight as the start

    void Skip(uint32_t ms)       // time the bot was not served
    {
        markMs += ms;
        if (bestMs)
            bestMs += ms;
    }

    void Restart(float x, float y, uint32_t now)
    {
        markX = x;
        markY = y;
        markMs = now;
        bestMs = 0;
    }

    Rule Look(float x, float y, float left, uint32_t now, uint32_t noNearerMs)
    {
        if (!bestMs || left < bestLeft - kProgressYards)
        {
            bestLeft = left;
            bestMs = now;
        }
        if (now - bestMs >= noNearerMs)
            return Rule::NoNearer;
        float const mx = x - markX, my = y - markY;
        if (mx * mx + my * my >= kMovedYards * kMovedYards)
        {
            markX = x;
            markY = y;
            markMs = now;
            return Rule::None;
        }
        return now - markMs < kStuckMs ? Rule::None : Rule::Still;
    }
};

// What is left of a plan, in yards: from the bot to the plan and along it to its end. Fed point by point, first to last.
// The first stretch the bot stands on counts (a plan may pass the same place twice, and the part behind the bot is cut off
// with every move); when it stands on none, the nearest. Stretches it doesn't run (ship, flight, portal) have no length.
class PlanMeter
{
public:
    PlanMeter(float x, float y, float z) : m_x(x), m_y(y), m_z(z) {}

    void Add(float x, float y, float z, bool runHere)
    {
        if (!m_points || !runHere)
            Try(x, y, z, m_length);
        else
        {
            float const dx = x - m_px, dy = y - m_py, dz = z - m_pz;
            float const len2 = dx * dx + dy * dy + dz * dz;
            float const len = std::sqrt(len2);
            float t = len2 > 0.0f ? ((m_x - m_px) * dx + (m_y - m_py) * dy + (m_z - m_pz) * dz) / len2 : 0.0f;
            t = std::min(1.0f, std::max(0.0f, t));
            Try(m_px + t * dx, m_py + t * dy, m_pz + t * dz, m_length + t * len);
            m_length += len;
        }
        m_px = x;
        m_py = y;
        m_pz = z;
        ++m_points;
    }

    bool Empty() const { return !m_points; }
    float Left() const { return m_points ? m_off + (m_length - m_at) : 0.0f; }

private:
    void Try(float x, float y, float z, float at)
    {
        if (m_onPlan)
            return;
        float const dx = x - m_x, dy = y - m_y, dz = z - m_z;
        float const off = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (m_tried && off >= m_off)
            return;
        m_tried = true;
        m_off = off;
        m_at = at;
        m_onPlan = off <= kOnPlanYards;
    }

    static constexpr float kOnPlanYards = 5.0f;
    float m_x, m_y, m_z;
    float m_px = 0, m_py = 0, m_pz = 0;
    float m_length = 0, m_off = 0, m_at = 0;
    uint32_t m_points = 0;
    bool m_tried = false, m_onPlan = false;
};

// The options of ".bot walktest start". Real time, whatever the walk speed.
struct Settings
{
    bool plan = false;                 // stoprules=plan: the new rules decide
    uint32_t liftExtraMs = 30000;      // liftextra=<seconds> on top of the lift's round trip
    uint32_t noNearerMs = 60000;       // nonearer=<seconds>
    uint32_t restarts = 3;             // restarts=<n>: longer plans that may start that clock again
    uint32_t planTimes = 3;            // plantimes=<n>: time allowed, times the longest plan
    uint32_t mostMs = 30 * 60 * 1000;  // mosttime=<minutes>: never more, unless the old rules allow more
};

enum class Option : uint8_t { NotMine, Taken, Bad };

// One word of the command in small letters. 'limit' is set when it was one of the limits.
inline Option ReadOption(std::string const& word, Settings& s, bool& limit)
{
    size_t const eq = word.find('=');
    if (eq == std::string::npos)
        return Option::NotMine;
    std::string const name = word.substr(0, eq), value = word.substr(eq + 1);
    if (name == "stoprules")
    {
        if (value != "plan" && value != "old")
            return Option::Bad;
        s.plan = value == "plan";
        return Option::Taken;
    }
    struct Row { char const* name; uint32_t* to; uint32_t least, most, unit; };
    Row const rows[] = {
        { "liftextra", &s.liftExtraMs, 0, 600, 1000 },
        { "nonearer", &s.noNearerMs, 20, 600, 1000 },
        { "restarts", &s.restarts, 0, 20, 1 },
        { "plantimes", &s.planTimes, 1, 10, 1 },
        { "mosttime", &s.mostMs, 2, 120, 60000 },
    };
    for (Row const& row : rows)
    {
        if (name != row.name)
            continue;
        if (value.empty() || value.size() > 5 || value.find_first_not_of("0123456789") != std::string::npos)
            return Option::Bad;
        uint32_t const n = static_cast<uint32_t>(std::stoul(value));
        if (n < row.least || n > row.most)
            return Option::Bad;
        *row.to = n * row.unit;
        limit = true;
        return Option::Taken;
    }
    return Option::NotMine;
}

// One look at a walking bot.
struct Sight
{
    uint32_t now = 0;
    float x = 0, y = 0;
    float straight = 0;          // flat to the goal
    bool hasPlan = false;
    float planLeft = 0;          // along the plan (PlanMeter), and straight on from its end to the goal
    float step = 0;              // moved since the last look
    void const* lift = nullptr;  // the lift the plan waits for or the bot stands on
    uint32_t liftRoundMs = 0;    // that lift's round trip
    bool carried = false;        // in the air on a taxi or aboard anything else that moves by itself
};

// The new rules. Every wait is bounded: a lift by its round trip, a longer plan by the number of restarts, a ride on
// anything else by the time allowed.
class PlanClocks
{
public:
    static constexpr uint32_t kFirstPlanMs = 10000;

    // At the start of a walk; Hopped after a hop. The restarts and the longest plan belong to the walk, so a hop keeps them.
    void Start(float x, float y, uint32_t now)
    {
        *this = PlanClocks();
        Hopped(x, y, now);
        m_startMs = now;
    }

    void Hopped(float x, float y, uint32_t now)
    {
        m_markX = x;
        m_markY = y;
        m_markMs = m_bestMs = m_lookMs = now;
        m_hasBest = m_hasStraight = false;
        m_lifts.clear();
    }

    void Skip(uint32_t ms)
    {
        m_markMs += ms;
        m_bestMs += ms;
        m_lookMs += ms;
        m_startMs += ms;
    }

    Rule Look(Sight const& s, Settings const& set)
    {
        uint32_t const since = s.now > m_lookMs ? s.now - m_lookMs : 0;
        m_lookMs = s.now;
        if (s.lift)
        {
            uint32_t& held = Held(s.lift);
            held += since;
            m_liftMs += since;
            m_markMs += since;
            m_bestMs += since;
            if (held >= s.liftRoundMs + set.liftExtraMs)
                return Rule::Lift;
        }
        else if (s.carried)
        {
            m_markMs += since;
            m_bestMs += since;
        }

        bool nearer = false;
        if (s.hasPlan)
        {
            bool const longer = m_hasBest && s.planLeft > m_bestLeft + kProgressYards &&
                s.planLeft > m_lastLeft + s.step + kProgressYards;
            // A leg that walks on from the last one begins with the plan of that one: the first seconds cost nothing.
            bool const first = s.now - m_startMs < kFirstPlanMs;
            bool const restart = longer && (first || m_restarts < set.restarts);
            if (restart && !first)
                ++m_restarts;
            if (!m_hasBest || restart)
                m_longest = std::max(m_longest, s.planLeft);
            nearer = !m_hasBest || restart || s.planLeft < m_bestLeft - kProgressYards;
            if (nearer)
                m_bestLeft = s.planLeft;
            m_hasBest = true;
            m_lastLeft = s.planLeft;
        }
        // The straight line only while there is no plan (a swim the core steers itself). Its best only ever falls, so
        // running to and fro is no progress.
        if (!m_hasStraight || s.straight < m_bestStraight - kProgressYards)
        {
            nearer = nearer || (m_hasStraight && !s.hasPlan);
            m_bestStraight = s.straight;
            m_hasStraight = true;
        }
        if (nearer)
            m_bestMs = s.now;
        if (s.now - m_bestMs >= set.noNearerMs)
            return Rule::NoNearer;

        if (Flat(s.x - m_markX, s.y - m_markY) >= kMovedYards)
        {
            m_markX = s.x;
            m_markY = s.y;
            m_markMs = s.now;
            return Rule::None;
        }
        return s.now - m_markMs < kStuckMs ? Rule::None : Rule::Still;
    }

    // The longest plan of the walk so far, first and restarts: the time allowed goes by it.
    float LongestPlan() const { return m_longest; }
    uint32_t Restarts() const { return m_restarts; }
    // Time spent at lifts: they don't run faster with the walk speed, so it is added to the time allowed.
    uint32_t LiftMs() const { return m_liftMs; }

private:
    uint32_t& Held(void const* lift)
    {
        for (auto& entry : m_lifts)
            if (entry.first == lift)
                return entry.second;
        m_lifts.emplace_back(lift, 0u);
        return m_lifts.back().second;
    }

    float m_markX = 0, m_markY = 0;
    uint32_t m_markMs = 0, m_bestMs = 0, m_lookMs = 0, m_startMs = 0;
    bool m_hasBest = false, m_hasStraight = false;
    float m_bestLeft = 0, m_lastLeft = 0, m_bestStraight = 0, m_longest = 0;
    uint32_t m_restarts = 0, m_liftMs = 0;
    std::vector<std::pair<void const*, uint32_t>> m_lifts; // time spent at each since the last hop
};

// The time allowed by the new rules: planMs (the longest plan times plantimes, at the walk speed) up to the most, never
// less than the old rules allow, and the time at lifts on top.
inline uint32_t PlanAllowedMs(uint32_t oldAllowedMs, uint32_t planMs, uint32_t liftMs, Settings const& set)
{
    return std::max(oldAllowedMs, std::min(planMs, set.mostMs)) + liftMs;
}

// The first time the old rules would have called the walk stuck, while the new ones decide.
struct OldMark
{
    Rule rule = Rule::None;
    uint32_t second = 0;
    bool closed = false; // the new rules have hopped the bot: the old ones have nothing more to say

    bool Open() const { return rule == Rule::None && !closed; }
};

// The result word under the old rules: "arrived" only when they would have let the walk go on to the end.
inline char const* OldWord(char const* result, OldMark const& mark)
{
    if (result[0] != 'a' || mark.rule == Rule::None)
        return result;
    return mark.rule == Rule::Time ? "failed" : "arrived-with-hops";
}

// The reason beside that word: an arrival that turns into "failed" gets one, as every failed line has (the scripts read
// "out of time" at its start).
inline char const* OldWhy(char const* result, OldMark const& mark, char const* why)
{
    return result[0] == 'a' && mark.rule == Rule::Time ? "out of time by the old rules, arrived later" : why;
}

inline char const* NewWord(char const* result, uint32_t hops)
{
    return result[0] != 'a' ? "failed" : hops ? "hops" : "arrived";
}

// The end of a result line, " new=arrived oldstuck=still@84"; "oldstuck=-" without a mark. The new rules may hop first
// (at 1x the old ones wait 90 s for progress): "oldstuck=-" with a hop, or on a walk that ended stuck, says nothing about the old rules.
inline std::string LineEnd(char const* result, uint32_t hops, OldMark const& mark)
{
    std::string end = std::string(" new=") + NewWord(result, hops) + " oldstuck=" + RuleName(mark.rule);
    if (mark.rule != Rule::None)
        end += "@" + std::to_string(mark.second);
    return end;
}

} // namespace WalkTestStop
} // namespace TortoiseBots
