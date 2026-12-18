#pragma once

// H0b (pull tactics s8, Jeff pre-approved 2026-12-18): the death recap. What hit a dungeon-run bot in the 10 s before it
// died, by source and spell (0 = melee), and who healed it, from the combat-log packets its own session already gets:
// SMSG_SPELLNONMELEEDAMAGELOG, SMSG_ATTACKERSTATEUPDATE (melee), SMSG_PERIODICAURALOG, SMSG_SPELLHEALLOG. Only the
// copy whose victim is the recipient counts (a broadcast reaches every bot near the fight). Counters only: the packet
// hook adds to the bot's 10 one-second buckets; the run's death line asks for the recap (DeathRecap.cpp, the glue).
// Pure: no core includes; tools/test_death_recap_policy.cpp.
// Remove when H4 is answered (a named cause for 80% of the healer first deaths at steps 135-138) and the danger map's
// top 5 steps each have a named top source, at C2 at the latest (telemetry register row 28).

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace TortoiseBots
{
namespace DeathRecap
{

constexpr std::uint32_t kBuckets = 10;           // one second each: the recap's window
constexpr std::size_t kBucketSources = 24;       // distinct (source, spell) pairs a bucket keeps; more are dropped
constexpr std::size_t kBucketHealers = 12;
constexpr std::size_t kTopSources = 5;
constexpr std::size_t kTopHealers = 3;
constexpr std::uint32_t kWipeDeathWindowMs = 60000; // the wipe line's deaths: those within this before the wipe

// Aura types of SMSG_PERIODICAURALOG (the core's SpellAuraDefines.h).
constexpr std::uint32_t kAuraPeriodicDamage = 3;
constexpr std::uint32_t kAuraPeriodicHeal = 8;
constexpr std::uint32_t kAuraObsModHealth = 20;
constexpr std::uint32_t kAuraPeriodicDamagePercent = 89;

// --- packets (1.12 layouts, as the core writes them) ---

inline bool ReadPacked(const std::uint8_t* p, std::size_t size, std::size_t& at, std::uint64_t& guid)
{
    if (at >= size)
        return false;
    std::uint8_t const mask = p[at++];
    guid = 0;
    for (int i = 0; i < 8; ++i)
        if (mask & (1u << i))
        {
            if (at >= size)
                return false;
            guid |= static_cast<std::uint64_t>(p[at++]) << (i * 8);
        }
    return true;
}

inline bool ReadU32(const std::uint8_t* p, std::size_t size, std::size_t& at, std::uint32_t& v)
{
    if (at + 4 > size)
        return false;
    v = static_cast<std::uint32_t>(p[at]) | static_cast<std::uint32_t>(p[at + 1]) << 8 |
        static_cast<std::uint32_t>(p[at + 2]) << 16 | static_cast<std::uint32_t>(p[at + 3]) << 24;
    at += 4;
    return true;
}

struct Event
{
    enum Kind : std::uint8_t
    {
        None,
        Damage,
        Heal,
    };
    Kind kind = None;
    std::uint64_t victim = 0;
    std::uint64_t source = 0;
    std::uint32_t spell = 0; // 0: melee
    std::uint32_t amount = 0;
};

// SMSG_SPELLNONMELEEDAMAGELOG: packed target, packed caster, uint32 spell, uint32 damage (after absorb, resist, block).
inline Event ParseSpellDamage(const std::uint8_t* p, std::size_t size)
{
    Event e;
    std::size_t at = 0;
    if (ReadPacked(p, size, at, e.victim) && ReadPacked(p, size, at, e.source) && ReadU32(p, size, at, e.spell) &&
        ReadU32(p, size, at, e.amount))
        e.kind = Event::Damage;
    return e;
}

// SMSG_ATTACKERSTATEUPDATE: uint32 hitInfo, packed attacker, packed target, uint32 total damage.
inline Event ParseMelee(const std::uint8_t* p, std::size_t size)
{
    Event e;
    std::size_t at = 0;
    std::uint32_t hitInfo = 0;
    if (ReadU32(p, size, at, hitInfo) && ReadPacked(p, size, at, e.source) && ReadPacked(p, size, at, e.victim) &&
        ReadU32(p, size, at, e.amount))
        e.kind = Event::Damage;
    return e;
}

// SMSG_PERIODICAURALOG: packed target, packed caster, uint32 spell, uint32 count (1), uint32 aura type, then for the
// damage types uint32 damage (after absorb and resist), for the heal types uint32 amount. Other types: none.
inline Event ParsePeriodic(const std::uint8_t* p, std::size_t size)
{
    Event e;
    std::size_t at = 0;
    std::uint32_t count = 0, aura = 0;
    if (!ReadPacked(p, size, at, e.victim) || !ReadPacked(p, size, at, e.source) || !ReadU32(p, size, at, e.spell) ||
        !ReadU32(p, size, at, count) || !count || !ReadU32(p, size, at, aura) || !ReadU32(p, size, at, e.amount))
        return Event();
    if (aura == kAuraPeriodicDamage || aura == kAuraPeriodicDamagePercent)
        e.kind = Event::Damage;
    else if (aura == kAuraPeriodicHeal || aura == kAuraObsModHealth)
        e.kind = Event::Heal;
    return e;
}

// SMSG_SPELLHEALLOG: packed target, packed caster, uint32 spell, uint32 amount.
inline Event ParseHeal(const std::uint8_t* p, std::size_t size)
{
    Event e;
    std::size_t at = 0;
    if (ReadPacked(p, size, at, e.victim) && ReadPacked(p, size, at, e.source) && ReadU32(p, size, at, e.spell) &&
        ReadU32(p, size, at, e.amount))
        e.kind = Event::Heal;
    return e;
}

// --- the per-bot buckets ---

struct Hit
{
    std::uint64_t source = 0;
    std::uint32_t spell = 0;
    std::uint32_t total = 0;
    std::uint32_t hits = 0;
};

struct HealIn
{
    std::uint64_t healer = 0;
    std::uint32_t total = 0;
};

struct Bucket
{
    std::uint32_t sec = 0; // 0: empty
    std::vector<Hit> hits;
    std::vector<HealIn> heals;
};

struct BotLog
{
    std::array<Bucket, kBuckets> buckets;
    std::uint32_t lastDamageSec = 0;

    static std::uint32_t SecOf(std::uint32_t nowMs) { return nowMs / 1000u + 1u; }

    Bucket& At(std::uint32_t sec)
    {
        Bucket& b = buckets[sec % kBuckets];
        if (b.sec != sec)
        {
            b.sec = sec;
            b.hits.clear();
            b.heals.clear();
        }
        return b;
    }

    void Add(Event const& e, std::uint32_t nowMs)
    {
        if (e.kind == Event::None || !e.amount)
            return;
        std::uint32_t const sec = SecOf(nowMs);
        Bucket& b = At(sec);
        if (e.kind == Event::Damage)
        {
            lastDamageSec = sec;
            for (Hit& h : b.hits)
                if (h.source == e.source && h.spell == e.spell)
                {
                    h.total += e.amount;
                    ++h.hits;
                    return;
                }
            if (b.hits.size() < kBucketSources)
                b.hits.push_back(Hit{e.source, e.spell, e.amount, 1});
            return;
        }
        for (HealIn& h : b.heals)
            if (h.healer == e.source)
            {
                h.total += e.amount;
                return;
            }
        if (b.heals.size() < kBucketHealers)
            b.heals.push_back(HealIn{e.source, e.amount});
    }
};

// What the recap tells: the damage taken and the heals in over the 10 s ending at the last hit taken.
struct Recap
{
    std::uint32_t taken = 0;
    std::uint32_t healed = 0;
    std::vector<Hit> top;           // the top kTopSources (source, spell) pairs by total
    std::vector<HealIn> healers;    // the top kTopHealers by total
};

inline Recap Summarize(BotLog const& log)
{
    Recap r;
    if (!log.lastDamageSec)
        return r;
    std::uint32_t const last = log.lastDamageSec;
    std::vector<Hit> hits;
    std::vector<HealIn> heals;
    for (Bucket const& b : log.buckets)
    {
        if (!b.sec || b.sec > last || last - b.sec >= kBuckets)
            continue;
        for (Hit const& h : b.hits)
        {
            r.taken += h.total;
            auto it = std::find_if(hits.begin(), hits.end(),
                [&](Hit const& o) { return o.source == h.source && o.spell == h.spell; });
            if (it == hits.end())
                hits.push_back(h);
            else
            {
                it->total += h.total;
                it->hits += h.hits;
            }
        }
        for (HealIn const& h : b.heals)
        {
            r.healed += h.total;
            auto it = std::find_if(heals.begin(), heals.end(), [&](HealIn const& o) { return o.healer == h.healer; });
            if (it == heals.end())
                heals.push_back(h);
            else
                it->total += h.total;
        }
    }
    std::stable_sort(hits.begin(), hits.end(), [](Hit const& a, Hit const& b) { return a.total > b.total; });
    std::stable_sort(heals.begin(), heals.end(), [](HealIn const& a, HealIn const& b) { return a.total > b.total; });
    if (hits.size() > kTopSources)
        hits.resize(kTopSources);
    if (heals.size() > kTopHealers)
        heals.resize(kTopHealers);
    r.top = std::move(hits);
    r.healers = std::move(heals);
    return r;
}

// The bots' logs by character guid low, sharded: the packet hook writes on map threads, the run's death line reads on
// the world thread. One shard lock per packet, held for a few vector steps.
class Store
{
public:
    void Add(std::uint32_t guidLow, Event const& e, std::uint32_t nowMs)
    {
        Shard& s = m_shards[guidLow % kShards];
        std::lock_guard<std::mutex> guard(s.lock);
        s.logs[guidLow].Add(e, nowMs);
    }
    // The recap, and the log cleared (the next death starts fresh).
    Recap Take(std::uint32_t guidLow)
    {
        Shard& s = m_shards[guidLow % kShards];
        std::lock_guard<std::mutex> guard(s.lock);
        auto const it = s.logs.find(guidLow);
        if (it == s.logs.end())
            return Recap();
        Recap const r = Summarize(it->second);
        s.logs.erase(it);
        return r;
    }
    void Drop(std::uint32_t guidLow)
    {
        Shard& s = m_shards[guidLow % kShards];
        std::lock_guard<std::mutex> guard(s.lock);
        s.logs.erase(guidLow);
    }

private:
    static constexpr std::size_t kShards = 32;
    struct Shard
    {
        std::mutex lock;
        std::unordered_map<std::uint32_t, BotLog> logs;
    };
    std::array<Shard, kShards> m_shards;
};

// --- the lines (names resolved by the glue) ---

struct SourceName
{
    std::string name;            // "?" when gone
    std::uint32_t entry = 0;     // 0 for a player
    std::string targetAtDeath;   // its victim's name at the line, "none", or "dead"
};

inline std::string SpellText(std::uint32_t spell)
{
    return spell ? std::to_string(spell) : std::string("melee");
}

// "taken X in 10 s: top 5 sources (Name entry spell|melee total, ...); heals in Y (top 3 healers: Name total, ...);
// attackers' targets: entry->target, ..." `names` answers for a source or a healer guid.
template <typename NameOf>
inline std::string RecapText(Recap const& r, NameOf const& nameOf)
{
    std::string out = "taken " + std::to_string(r.taken) + " in 10 s: top " + std::to_string(r.top.size()) +
        " sources (";
    std::vector<std::uint64_t> sources;
    for (std::size_t i = 0; i < r.top.size(); ++i)
    {
        Hit const& h = r.top[i];
        SourceName const n = nameOf(h.source);
        out += (i ? ", " : "") + n.name + " " + std::to_string(n.entry) + " " + SpellText(h.spell) + " " +
            std::to_string(h.total);
        if (std::find(sources.begin(), sources.end(), h.source) == sources.end())
            sources.push_back(h.source);
    }
    out += "); heals in " + std::to_string(r.healed) + " (top " + std::to_string(r.healers.size()) + " healers: ";
    for (std::size_t i = 0; i < r.healers.size(); ++i)
        out += (i ? ", " : "") + nameOf(r.healers[i].healer).name + " " + std::to_string(r.healers[i].total);
    out += "); attackers' targets: ";
    for (std::size_t i = 0; i < sources.size(); ++i)
    {
        SourceName const n = nameOf(sources[i]);
        out += (i ? ", " : "") + (n.entry ? std::to_string(n.entry) : n.name) + "->" + n.targetAtDeath;
    }
    if (sources.empty())
        out += "none";
    return out;
}

// One death the wipe line may tell: the bot, when, and its top sources as "Name entry spell|melee" with their totals.
struct DeathNote
{
    std::string bot;
    std::uint32_t atMs = 0;
    std::vector<std::pair<std::string, std::uint32_t>> sources;
};

// Keeps the run's recent deaths (older than twice the wipe window are dropped as a new one comes).
inline void NoteDeath(std::vector<DeathNote>& deaths, DeathNote note)
{
    std::uint32_t const now = note.atMs;
    deaths.erase(std::remove_if(deaths.begin(), deaths.end(),
        [&](DeathNote const& d) { return now - d.atMs > 2 * kWipeDeathWindowMs; }), deaths.end());
    deaths.push_back(std::move(note));
}

// The wipe line's tail: "; deaths: A +0s, B +3s; top: Name entry spell total, ... (3)". The deaths within
// kWipeDeathWindowMs before now, in order; the list is cleared. Empty when there are none.
inline std::string WipeTail(std::vector<DeathNote>& deaths, std::uint32_t nowMs)
{
    std::vector<DeathNote> in;
    for (DeathNote const& d : deaths)
        if (nowMs - d.atMs <= kWipeDeathWindowMs)
            in.push_back(d);
    deaths.clear();
    if (in.empty())
        return std::string();
    std::stable_sort(in.begin(), in.end(), [](DeathNote const& a, DeathNote const& b) { return a.atMs < b.atMs; });
    std::string out = "; deaths: ";
    std::vector<std::pair<std::string, std::uint32_t>> sum;
    for (std::size_t i = 0; i < in.size(); ++i)
    {
        out += (i ? ", " : "") + in[i].bot + " +" + std::to_string((in[i].atMs - in[0].atMs) / 1000u) + "s";
        for (auto const& s : in[i].sources)
        {
            auto it = std::find_if(sum.begin(), sum.end(), [&](auto const& o) { return o.first == s.first; });
            if (it == sum.end())
                sum.push_back(s);
            else
                it->second += s.second;
        }
    }
    std::stable_sort(sum.begin(), sum.end(), [](auto const& a, auto const& b) { return a.second > b.second; });
    if (sum.size() > 3)
        sum.resize(3);
    out += "; top:";
    for (std::size_t i = 0; i < sum.size(); ++i)
        out += (i ? ", " : " ") + sum[i].first + " " + std::to_string(sum[i].second);
    if (sum.empty())
        out += " none";
    return out;
}

} // namespace DeathRecap
} // namespace TortoiseBots
