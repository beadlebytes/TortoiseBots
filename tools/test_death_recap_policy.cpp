// H0b: the death recap (runtime/DeathRecapPolicy.h).
#include "../runtime/DeathRecapPolicy.h"

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using namespace TortoiseBots::DeathRecap;

namespace
{
struct Bytes
{
    std::vector<std::uint8_t> b;
    Bytes& Packed(std::uint64_t g)
    {
        std::uint8_t mask = 0;
        std::vector<std::uint8_t> parts;
        for (int i = 0; i < 8; ++i)
            if ((g >> (i * 8)) & 0xFF)
            {
                mask |= std::uint8_t(1u << i);
                parts.push_back(std::uint8_t((g >> (i * 8)) & 0xFF));
            }
        b.push_back(mask);
        b.insert(b.end(), parts.begin(), parts.end());
        return *this;
    }
    Bytes& U32(std::uint32_t v)
    {
        for (int i = 0; i < 4; ++i)
            b.push_back(std::uint8_t(v >> (i * 8)));
        return *this;
    }
    Bytes& U8(std::uint8_t v)
    {
        b.push_back(v);
        return *this;
    }
};

std::uint64_t const kBot = 0x0000000000000042ull;       // a player guid
std::uint64_t const kMob = 0xF130000268000123ull;       // a creature guid (entry 622)
std::uint64_t const kHealer = 0x0000000000000043ull;
}

int main()
{
    // Spell damage: victim, caster, spell, damage, then the rest.
    Bytes sd;
    sd.Packed(kBot).Packed(kMob).U32(6660).U32(120).U8(0).U32(0).U32(0).U8(0).U8(0).U32(0).U32(0).U8(0);
    Event e = ParseSpellDamage(sd.b.data(), sd.b.size());
    CHECK(e.kind == Event::Damage && e.victim == kBot && e.source == kMob && e.spell == 6660 && e.amount == 120);
    // Truncated: none.
    CHECK(ParseSpellDamage(sd.b.data(), 5).kind == Event::None);
    // Melee: hitInfo, attacker, target, total.
    Bytes ml;
    ml.U32(2).Packed(kMob).Packed(kBot).U32(80).U8(1).U32(0).U32(0).U32(80).U32(0).U32(0);
    e = ParseMelee(ml.b.data(), ml.b.size());
    CHECK(e.kind == Event::Damage && e.victim == kBot && e.source == kMob && e.spell == 0 && e.amount == 80);
    // Periodic damage and heal; an energize is none.
    Bytes pd;
    pd.Packed(kBot).Packed(kMob).U32(172).U32(1).U32(kAuraPeriodicDamage).U32(30).U32(5).U32(0).U32(0);
    e = ParsePeriodic(pd.b.data(), pd.b.size());
    CHECK(e.kind == Event::Damage && e.spell == 172 && e.amount == 30);
    Bytes ph;
    ph.Packed(kBot).Packed(kHealer).U32(774).U32(1).U32(kAuraPeriodicHeal).U32(50);
    e = ParsePeriodic(ph.b.data(), ph.b.size());
    CHECK(e.kind == Event::Heal && e.source == kHealer && e.amount == 50);
    Bytes pe;
    pe.Packed(kBot).Packed(kHealer).U32(1).U32(1).U32(24).U32(0).U32(50);
    CHECK(ParsePeriodic(pe.b.data(), pe.b.size()).kind == Event::None);
    // A heal.
    Bytes hl;
    hl.Packed(kBot).Packed(kHealer).U32(2050).U32(300).U8(0);
    e = ParseHeal(hl.b.data(), hl.b.size());
    CHECK(e.kind == Event::Heal && e.source == kHealer && e.spell == 2050 && e.amount == 300);

    // The buckets: hits within the 10 s before the last hit count; older ones do not.
    BotLog log;
    Event melee{Event::Damage, kBot, kMob, 0, 80};
    Event bolt{Event::Damage, kBot, kMob, 6660, 120};
    Event heal{Event::Heal, kBot, kHealer, 2050, 300};
    log.Add(bolt, 1000);       // sec 2: out of the window by the end
    log.Add(melee, 12000);     // sec 13
    log.Add(melee, 12500);
    log.Add(bolt, 15000);
    log.Add(heal, 15500);
    log.Add(Event{Event::Damage, kBot, kMob, 6660, 0}, 15600); // a zero hit is nothing
    log.Add(melee, 20000);     // sec 21: the last hit
    Recap r = Summarize(log);
    CHECK(r.taken == 80 * 3 + 120 && r.healed == 300);
    CHECK(r.top.size() == 2 && r.top[0].spell == 0 && r.top[0].total == 240 && r.top[0].hits == 3);
    CHECK(r.top[1].spell == 6660 && r.top[1].total == 120);
    CHECK(r.healers.size() == 1 && r.healers[0].healer == kHealer);
    // The ring reuses a bucket 10 s later: the old second is gone.
    log.Add(melee, 22000);     // sec 23 replaces sec 13's slot
    r = Summarize(log);
    CHECK(r.taken == 80 * 2 + 120);
    // Nothing taken: an empty recap.
    CHECK(Summarize(BotLog()).taken == 0 && Summarize(BotLog()).top.empty());
    // Top 5 only, by total.
    BotLog many;
    for (std::uint32_t s = 1; s <= 7; ++s)
        many.Add(Event{Event::Damage, kBot, kMob, s, s * 10}, 5000);
    r = Summarize(many);
    CHECK(r.top.size() == kTopSources && r.top[0].spell == 7 && r.top[4].spell == 3);

    // The store: per bot, used up by Take.
    Store store;
    store.Add(7, melee, 1000);
    store.Add(7, heal, 1100);
    store.Add(8, bolt, 1000);
    r = store.Take(7);
    CHECK(r.taken == 80 && r.healed == 300);
    CHECK(store.Take(7).taken == 0);
    store.Drop(8);
    CHECK(store.Take(8).taken == 0);

    // The line text.
    BotLog one;
    one.Add(melee, 1000);
    one.Add(bolt, 1200);
    one.Add(heal, 1300);
    auto const nameOf = [](std::uint64_t g)
    {
        SourceName n;
        if (g == kMob)
        {
            n.name = "Goblin Engineer";
            n.entry = 622;
            n.targetAtDeath = "Tanky";
        }
        else
        {
            n.name = "Healy";
            n.targetAtDeath = "none";
        }
        return n;
    };
    std::string const text = RecapText(Summarize(one), nameOf);
    CHECK(text == "taken 200 in 10 s: top 2 sources (Goblin Engineer 622 6660 120, Goblin Engineer 622 melee 80); "
                  "heals in 300 (top 1 healers: Healy 300); attackers' targets: 622->Tanky");
    CHECK(RecapText(Recap(), nameOf) ==
        "taken 0 in 10 s: top 0 sources (); heals in 0 (top 0 healers: ); attackers' targets: none");

    // The wipe tail: the deaths within 60 s, in order, and the top 3 sources summed.
    std::vector<DeathNote> deaths;
    NoteDeath(deaths, DeathNote{"Old", 1000, {{"Rat 1 melee", 5}}});
    NoteDeath(deaths, DeathNote{"Healy", 200000, {{"Goblin Engineer 622 6660", 400}, {"Golem 2520 melee", 300}}});
    CHECK(deaths.size() == 1); // "Old" fell out (older than twice the window)
    NoteDeath(deaths, DeathNote{"Tanky", 203500, {{"Golem 2520 melee", 900}}});
    NoteDeath(deaths, DeathNote{"Dps", 205000, {{"Trogg 1 melee", 100}, {"Goblin Engineer 622 6660", 50}}});
    std::string const tail = WipeTail(deaths, 206000);
    CHECK(tail == "; deaths: Healy +0s, Tanky +3s, Dps +5s; top: Golem 2520 melee 1200, Goblin Engineer 622 6660 450, "
                  "Trogg 1 melee 100");
    CHECK(deaths.empty());
    CHECK(WipeTail(deaths, 206000).empty());
    // A death older than the window is left out.
    NoteDeath(deaths, DeathNote{"Late", 100000, {}});
    CHECK(WipeTail(deaths, 200000).empty());
    NoteDeath(deaths, DeathNote{"Bare", 100000, {}});
    CHECK(WipeTail(deaths, 101000) == "; deaths: Bare +0s; top: none");

    std::cout << "death recap policy: ok\n";
    return 0;
}
