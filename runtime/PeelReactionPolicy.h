#pragma once

// PeelReaction (Jeff, 2026-12-17: "the tank will run to the healer to peel the mob off the healer"): a measurement,
// no behaviour. For a dungeon run, each mob that starts hitting the healer or a cloth damage dealer opens a span; the
// span closes when that mob's victim is a tank (taken), or when the mob is gone from every party bot (it died, was
// crowd controlled into dropping its victim, or its victim died). One bot_events.csv row per closed span:
//   PeelReaction, <outcome>, <entry> on <victim> (<healer|cloth>), <ms>, <victim hp % at start>, <lowest hp %>
// so a rerun shows how fast the tank takes a mob off the healer today, before any peel change lands.
// Pure: the glue (Commander.cpp, ReadPeelSamples) feeds one sample per mob per tick.

#include <algorithm>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace TortoiseBots
{
namespace PeelReaction
{
    // One mob hitting one party bot this tick.
    struct Sample
    {
        std::uint64_t mob = 0;
        std::uint32_t entry = 0;
        std::string victim;     // the victim bot's name
        bool onHealer = false;  // the victim is a healer
        bool onCloth = false;   // ... a mage, a warlock, or a priest not healing
        bool onTank = false;    // ... the lead bot or another tank
        float victimHpPct = 100.0f;
    };

    enum class Outcome
    {
        Taken, // the mob's victim became a tank
        Ended  // the mob left every party bot first (dead, cc'd, its victim dead) or the run's fight ended
    };

    struct Event
    {
        Outcome outcome = Outcome::Ended;
        std::uint32_t entry = 0;
        std::string victim;
        bool healer = false;
        std::uint32_t ms = 0;
        float hpStart = 100.0f;
        float hpLow = 100.0f;
    };

    struct Span
    {
        std::uint32_t entry = 0;
        std::string victim;
        bool healer = false;
        std::uint32_t ms = 0;
        float hpStart = 100.0f;
        float hpLow = 100.0f;
    };

    struct Tracker
    {
        std::unordered_map<std::uint64_t, Span> open;
    };

    inline const char* OutcomeName(Outcome o)
    {
        return o == Outcome::Taken ? "taken" : "ended";
    }

    // One tick of `dt` ms. A mob sampled on the healer or cloth with no span opens one (0 ms). An open span's mob:
    // on a tank now -> Taken; still on a healer or cloth (the same bot or another) -> its time grows by dt and the
    // lowest victim health is kept (a switch to another non-tank keeps the first victim, which the span is about);
    // not sampled at all -> Ended. A mob on a non-healer, non-cloth bot keeps its span open and counting: the tank has
    // not peeled it yet. Events come out in mob-guid order, so a test reads them deterministically.
    inline void Update(Tracker& t, const std::vector<Sample>& now, std::uint32_t dt, std::vector<Event>& out)
    {
        std::unordered_set<std::uint64_t> seen;
        std::vector<std::uint64_t> closed;
        std::vector<Event> events;
        for (const Sample& s : now)
        {
            if (!seen.insert(s.mob).second)
                continue;
            auto it = t.open.find(s.mob);
            if (it == t.open.end())
            {
                if (!s.onTank && (s.onHealer || s.onCloth))
                {
                    Span span;
                    span.entry = s.entry;
                    span.victim = s.victim;
                    span.healer = s.onHealer;
                    span.hpStart = s.victimHpPct;
                    span.hpLow = s.victimHpPct;
                    t.open.emplace(s.mob, span);
                }
                continue;
            }
            Span& span = it->second;
            span.ms += dt;
            if (s.onTank)
            {
                Event e;
                e.outcome = Outcome::Taken;
                e.entry = span.entry;
                e.victim = span.victim;
                e.healer = span.healer;
                e.ms = span.ms;
                e.hpStart = span.hpStart;
                e.hpLow = span.hpLow;
                events.push_back(e);
                closed.push_back(s.mob);
                continue;
            }
            if (s.victim == span.victim)
                span.hpLow = std::min(span.hpLow, s.victimHpPct);
        }
        for (auto const& [mob, span] : t.open)
        {
            if (seen.count(mob))
                continue;
            Event e;
            e.outcome = Outcome::Ended;
            e.entry = span.entry;
            e.victim = span.victim;
            e.healer = span.healer;
            e.ms = span.ms + dt;
            e.hpStart = span.hpStart;
            e.hpLow = span.hpLow;
            events.push_back(e);
            closed.push_back(mob);
        }
        // Deterministic order: by mob guid.
        std::vector<std::pair<std::uint64_t, Event>> keyed;
        std::size_t i = 0;
        for (std::uint64_t mob : closed)
            keyed.emplace_back(mob, events[i++]);
        std::sort(keyed.begin(), keyed.end(),
            [](const auto& a, const auto& b) { return a.first < b.first; });
        for (auto const& [mob, e] : keyed)
        {
            t.open.erase(mob);
            out.push_back(e);
        }
    }

    // The run left its fight (or stopped): every open span ends now.
    inline void Flush(Tracker& t, std::vector<Event>& out)
    {
        Update(t, {}, 0, out);
    }

    // The row's detail fields: "<entry> on <victim> (healer|cloth)", ms, hp at start, lowest hp.
    inline std::string Subject(const Event& e)
    {
        return std::to_string(e.entry) + " on " + e.victim + (e.healer ? " (healer)" : " (cloth)");
    }

    inline std::string Pct(float v)
    {
        int const r = static_cast<int>(v + 0.5f);
        return std::to_string(r < 0 ? 0 : r > 100 ? 100 : r);
    }
}
}
