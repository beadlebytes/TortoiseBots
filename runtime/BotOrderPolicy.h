#pragma once

// `.bot make`: pool bots made to order (Jeff 2026-12-17). A game master or the
// server console asks for N free-roaming pool bots with any of: faction, race,
// class, role or spec, gender, a level or level range (random or spread evenly),
// gear (quality, item level or tier), where to put them, a name style, and
// whether they log in now or are only created (kitted, placed, then logged out
// to wait in the pool). Every switch left open is drawn at random among the
// combinations the server allows; a seed makes the draw repeatable, and a dry
// run prints the draw without making anything.
//
// Pure policy: the grammar and the draw. No core/engine headers; unit-tested
// standalone (tools/test_bot_order_policy.cpp). BotOrderService makes the bots.

#include "HireSpecPolicy.h"

#include <cstdint>
#include <cstdlib>
#include <functional>
#include <random>
#include <sstream>
#include <string>
#include <vector>
#include <algorithm>

namespace TortoiseBots
{
namespace BotOrder
{

constexpr uint32_t kMaxCount = 200;    // bots per order
constexpr uint8_t kMaxLevel = 60;

// Core race ids (SharedDefines.h, Turtle: goblin 9, high elf 10).
constexpr uint8_t kRaceHuman = 1, kRaceOrc = 2, kRaceDwarf = 3, kRaceNightElf = 4, kRaceUndead = 5,
    kRaceTauren = 6, kRaceGnome = 7, kRaceTroll = 8, kRaceGoblin = 9, kRaceHighElf = 10;
constexpr uint8_t kGenderMale = 0, kGenderFemale = 1;

enum class Faction : uint8_t { Any, Alliance, Horde };
enum class Gear : uint8_t { Default, Quality, Ilvl, Tier };
enum class Place : uint8_t { Default, Zone, At, Near };
// Name styles of BotNames.h (rp, compound, fun); Mixed keeps the server's weights.
enum class Names : uint8_t { Mixed, Rp, Compound, Fun };

struct Request
{
    uint32_t count = 0;
    Faction faction = Faction::Any;
    uint8_t race = 0;           // 0 = open
    uint8_t cls = 0;            // 0 = open
    uint8_t role = 0;           // kHireRole* bit, 0 = open
    std::string spec;           // a spec word (needs a class), empty = open
    int gender = -1;            // -1 = open
    uint8_t levelMin = 1;
    uint8_t levelMax = kMaxLevel;
    bool spread = false;        // levels spread evenly over the range instead of drawn
    Gear gear = Gear::Default;
    uint32_t gearValue = 0;     // quality 2-4, item level, or tier
    Place place = Place::Default;
    uint32_t zone = 0;
    uint32_t map = 0;
    float x = 0, y = 0, z = 0;
    std::string nearName;           // a player's name
    Names names = Names::Mixed;
    bool login = true;          // false: create, kit, place, then log out
    // `park` (login only; BotParkPolicy.h): each bot gets no AI turn until it is bound (a group or a run), at most
    // 10 min, except in a fight, dead or teleporting.
    bool park = false;
    bool dry = false;
    bool seedSet = false;
    uint32_t seed = 0;
};

struct Pick
{
    uint8_t race = 0;
    uint8_t cls = 0;
    uint8_t gender = 0;
    uint8_t role = 0;
    int specIndex = -1;
    uint8_t level = 1;
};

inline bool IsAllianceRace(uint8_t race)
{
    return race == kRaceHuman || race == kRaceDwarf || race == kRaceNightElf || race == kRaceGnome || race == kRaceHighElf;
}

inline bool IsHordeRace(uint8_t race)
{
    return race == kRaceOrc || race == kRaceUndead || race == kRaceTauren || race == kRaceTroll || race == kRaceGoblin;
}

inline std::string Lower(std::string s)
{
    for (char& c : s)
        if (c >= 'A' && c <= 'Z')
            c = char(c - 'A' + 'a');
    return s;
}

inline uint8_t ParseClassWord(std::string const& w)
{
    static struct { char const* word; uint8_t id; } const table[] = {
        {"warrior", kHireClassWarrior}, {"paladin", kHireClassPaladin}, {"hunter", kHireClassHunter},
        {"rogue", kHireClassRogue}, {"priest", kHireClassPriest}, {"shaman", kHireClassShaman},
        {"mage", kHireClassMage}, {"warlock", kHireClassWarlock}, {"druid", kHireClassDruid},
    };
    for (auto const& e : table)
        if (w == e.word)
            return e.id;
    return 0;
}

inline uint8_t ParseRaceWord(std::string const& w)
{
    static struct { char const* word; uint8_t id; } const table[] = {
        {"human", kRaceHuman}, {"orc", kRaceOrc}, {"dwarf", kRaceDwarf}, {"nightelf", kRaceNightElf},
        {"ne", kRaceNightElf}, {"undead", kRaceUndead}, {"forsaken", kRaceUndead}, {"tauren", kRaceTauren},
        {"gnome", kRaceGnome}, {"troll", kRaceTroll}, {"goblin", kRaceGoblin}, {"highelf", kRaceHighElf},
        {"he", kRaceHighElf},
    };
    for (auto const& e : table)
        if (w == e.word)
            return e.id;
    return 0;
}

inline uint8_t ParseRoleWord(std::string const& w)
{
    if (w == "tank")
        return kHireRoleTank;
    if (w == "healer" || w == "heal")
        return kHireRoleHealer;
    if (w == "dps")
        return kHireRoleDps;
    return 0;
}

inline bool ParseUint(std::string const& s, uint32_t& out)
{
    if (s.empty() || s.size() > 9)
        return false;
    for (char c : s)
        if (c < '0' || c > '9')
            return false;
    out = static_cast<uint32_t>(std::strtoul(s.c_str(), nullptr, 10));
    return true;
}

inline bool ParseFloat(std::string const& s, float& out)
{
    if (s.empty())
        return false;
    char* end = nullptr;
    out = std::strtof(s.c_str(), &end);
    return end && *end == '\0';
}

// The command text after `.bot make`. Empty error: ok.
inline std::string Parse(std::string const& text, Request& q)
{
    std::istringstream in(text);
    std::string token;
    bool counted = false;
    while (in >> token)
    {
        std::string const t = Lower(token);
        uint32_t n = 0;
        if (!counted && ParseUint(t, n))
        {
            if (n < 1 || n > kMaxCount)
                return "count must be 1 to " + std::to_string(kMaxCount);
            q.count = n;
            counted = true;
            continue;
        }
        size_t const eq = t.find('=');
        std::string const key = eq == std::string::npos ? t : t.substr(0, eq);
        std::string const val = eq == std::string::npos ? "" : t.substr(eq + 1);
        if (eq == std::string::npos)
        {
            // Flags and bare words: a class, race, role or faction word reads as its switch.
            if (t == "dry" || t == "dryrun")
                q.dry = true;
            else if (t == "spread")
                q.spread = true;
            else if (t == "park")
                q.park = true;
            else if (t == "login")
                q.login = true;
            else if (t == "create")
                q.login = false;
            else if (t == "alliance" || t == "horde")
                q.faction = t == "alliance" ? Faction::Alliance : Faction::Horde;
            else if (t == "male" || t == "female")
                q.gender = t == "male" ? kGenderMale : kGenderFemale;
            else if (ParseClassWord(t))
                q.cls = ParseClassWord(t);
            else if (ParseRaceWord(t))
                q.race = ParseRaceWord(t);
            else if (ParseRoleWord(t))
                q.role = ParseRoleWord(t);
            else
                return "unknown word \"" + token + "\"";
            continue;
        }
        if (key == "faction")
        {
            if (val == "alliance" || val == "a")
                q.faction = Faction::Alliance;
            else if (val == "horde" || val == "h")
                q.faction = Faction::Horde;
            else if (val == "any")
                q.faction = Faction::Any;
            else
                return "faction is alliance, horde or any";
        }
        else if (key == "race")
        {
            if (!(q.race = ParseRaceWord(val)))
                return "unknown race \"" + val + "\"";
        }
        else if (key == "class")
        {
            if (!(q.cls = ParseClassWord(val)))
                return "unknown class \"" + val + "\"";
        }
        else if (key == "role")
        {
            if (!(q.role = ParseRoleWord(val)))
                return "role is tank, healer or dps";
        }
        else if (key == "spec")
        {
            if (val.size() < 3)
                return "spec needs a word of 3 letters or more, for example spec=frost";
            q.spec = val;
        }
        else if (key == "gender")
        {
            if (val != "male" && val != "female")
                return "gender is male or female";
            q.gender = val == "male" ? kGenderMale : kGenderFemale;
        }
        else if (key == "level")
        {
            size_t const dash = val.find('-');
            uint32_t lo = 0, hi = 0;
            if (dash == std::string::npos ? !ParseUint(val, lo) :
                !ParseUint(val.substr(0, dash), lo) || !ParseUint(val.substr(dash + 1), hi))
                return "level is N or N-M, for example level=18-24";
            if (dash == std::string::npos)
                hi = lo;
            if (lo < 1 || hi > kMaxLevel || lo > hi)
                return "level must be within 1-60, low to high";
            q.levelMin = static_cast<uint8_t>(lo);
            q.levelMax = static_cast<uint8_t>(hi);
        }
        else if (key == "gear")
        {
            if (val == "default")
                q.gear = Gear::Default;
            else if (val == "green" || val == "blue" || val == "purple")
            {
                q.gear = Gear::Quality;
                q.gearValue = val == "green" ? 2 : val == "blue" ? 3 : 4;
            }
            else
                return "gear is default, green, blue or purple (or ilvl=N, tier=N)";
        }
        else if (key == "ilvl")
        {
            if (!ParseUint(val, n) || n < 1 || n > 100)
                return "ilvl must be 1 to 100";
            q.gear = Gear::Ilvl;
            q.gearValue = n;
        }
        else if (key == "tier")
        {
            if (!ParseUint(val, n) || n > 7)
                return "tier must be 0 to 7";
            q.gear = Gear::Tier;
            q.gearValue = n;
        }
        else if (key == "zone")
        {
            if (q.place != Place::Default)
                return "give one place only: zone=, at= or near=";
            if (!ParseUint(val, n) || !n)
                return "zone is a zone id, for example zone=12";
            q.place = Place::Zone;
            q.zone = n;
        }
        else if (key == "at")
        {
            if (q.place != Place::Default)
                return "give one place only: zone=, at= or near=";
            std::vector<std::string> parts;
            std::stringstream ss(val);
            std::string part;
            while (std::getline(ss, part, ','))
                parts.push_back(part);
            if (parts.size() != 4 || !ParseUint(parts[0], q.map) || !ParseFloat(parts[1], q.x) ||
                !ParseFloat(parts[2], q.y) || !ParseFloat(parts[3], q.z))
                return "at is map,x,y,z, for example at=0,-9466,21,56";
            q.place = Place::At;
        }
        else if (key == "near")
        {
            if (q.place != Place::Default)
                return "give one place only: zone=, at= or near=";
            if (val.empty())
                return "near needs a player name";
            q.place = Place::Near;
            q.nearName = token.substr(eq + 1); // the name as typed
        }
        else if (key == "names")
        {
            if (val == "mixed")
                q.names = Names::Mixed;
            else if (val == "rp")
                q.names = Names::Rp;
            else if (val == "compound")
                q.names = Names::Compound;
            else if (val == "fun")
                q.names = Names::Fun;
            else
                return "names is mixed, rp, compound or fun";
        }
        else if (key == "park")
        {
            if (val == "1" || val == "on" || val == "yes")
                q.park = true;
            else if (val == "0" || val == "off" || val == "no")
                q.park = false;
            else
                return "park is 1 or 0";
        }
        else if (key == "mode")
        {
            if (val == "login")
                q.login = true;
            else if (val == "create")
                q.login = false;
            else
                return "mode is login or create";
        }
        else if (key == "seed")
        {
            if (!ParseUint(val, n))
                return "seed is a number";
            q.seed = n;
            q.seedSet = true;
        }
        else
            return "unknown switch \"" + key + "\"";
    }
    if (!counted)
        return "give the number of bots first, for example .bot make 10 class=mage level=18-24";
    if (!q.spec.empty() && !q.cls)
        return "spec needs a class, for example class=mage spec=frost";
    if (q.race && q.faction == Faction::Alliance && !IsAllianceRace(q.race))
        return "that race is not Alliance";
    if (q.race && q.faction == Faction::Horde && !IsHordeRace(q.race))
        return "that race is not Horde";
    if (q.spread && q.levelMin == q.levelMax)
        return "spread needs a level range, for example level=10-60 spread";
    if (q.park && !q.login)
        return "park needs login (a created bot logs out)";
    return std::string();
}

// The spec options of a class that fit the request (role, spec word, shaman tank switch).
inline std::vector<int> SpecChoices(Request const& q, uint8_t cls, bool shamanTank)
{
    std::vector<int> out;
    uint32_t count = 0;
    HireSpecOption const* options = HireSpecOptions(cls, count);
    if (!options)
        return out;
    int const wanted = q.spec.empty() ? -1 : HireSpecIndexForWord(cls, q.spec);
    if (!q.spec.empty() && wanted < 0)
        return out;
    for (uint32_t i = 0; i < count; ++i)
    {
        if (wanted >= 0 && static_cast<int>(i) != wanted)
            continue;
        if (q.role && options[i].role != q.role)
            continue;
        // Shaman row 3 is the experimental tank (AiPlayerbot.ShamanTankEnabled).
        if (cls == kHireClassShaman && i == 3 && !shamanTank)
            continue;
        out.push_back(static_cast<int>(i));
    }
    return out;
}

inline bool RaceFits(Request const& q, uint8_t race)
{
    if (q.race && race != q.race)
        return false;
    if (q.faction == Faction::Alliance && !IsAllianceRace(race))
        return false;
    if (q.faction == Faction::Horde && !IsHordeRace(race))
        return false;
    return true;
}

// The draw: q.count picks, each switch left open drawn at random among the valid
// combinations. validCombo(race, class) is the server's own list (playercreateinfo).
// The class is drawn first, then its race, so a class with many races is not more
// likely. Empty error: ok.
inline std::string Draw(Request const& q, std::function<bool(uint8_t, uint8_t)> const& validCombo, bool shamanTank,
    std::mt19937& rng, std::vector<Pick>& out)
{
    static uint8_t const kClasses[] = {kHireClassWarrior, kHireClassPaladin, kHireClassHunter, kHireClassRogue,
        kHireClassPriest, kHireClassShaman, kHireClassMage, kHireClassWarlock, kHireClassDruid};
    struct ClassChoice { uint8_t cls; std::vector<uint8_t> races; std::vector<int> specs; };
    std::vector<ClassChoice> classes;
    for (uint8_t cls : kClasses)
    {
        if (q.cls && cls != q.cls)
            continue;
        ClassChoice c{cls, {}, SpecChoices(q, cls, shamanTank)};
        if (c.specs.empty())
            continue;
        for (uint8_t race = kRaceHuman; race <= kRaceHighElf; ++race)
            if (RaceFits(q, race) && validCombo(race, cls))
                c.races.push_back(race);
        if (!c.races.empty())
            classes.push_back(c);
    }
    if (classes.empty())
        return "no race and class on this server fits those switches";
    auto roll = [&rng](size_t n) { return std::uniform_int_distribution<size_t>(0, n - 1)(rng); };
    out.clear();
    for (uint32_t i = 0; i < q.count; ++i)
    {
        ClassChoice const& c = classes[roll(classes.size())];
        Pick p;
        p.cls = c.cls;
        p.race = c.races[roll(c.races.size())];
        p.specIndex = c.specs[roll(c.specs.size())];
        uint32_t optionCount = 0;
        p.role = HireSpecOptions(p.cls, optionCount)[p.specIndex].role;
        p.gender = q.gender >= 0 ? static_cast<uint8_t>(q.gender) : static_cast<uint8_t>(roll(2));
        if (q.spread && q.count > 1)
            p.level = static_cast<uint8_t>(q.levelMin + (i * (q.levelMax - q.levelMin) + (q.count - 1) / 2) / (q.count - 1));
        else if (q.spread)
            p.level = q.levelMin;
        else
            p.level = static_cast<uint8_t>(q.levelMin + roll(q.levelMax - q.levelMin + 1));
        out.push_back(p);
    }
    return std::string();
}

inline char const* ClassName(uint8_t cls)
{
    switch (cls)
    {
        case kHireClassWarrior: return "warrior";
        case kHireClassPaladin: return "paladin";
        case kHireClassHunter: return "hunter";
        case kHireClassRogue: return "rogue";
        case kHireClassPriest: return "priest";
        case kHireClassShaman: return "shaman";
        case kHireClassMage: return "mage";
        case kHireClassWarlock: return "warlock";
        case kHireClassDruid: return "druid";
        default: return "?";
    }
}

inline char const* RaceName(uint8_t race)
{
    static char const* const names[] = {"?", "human", "orc", "dwarf", "night elf", "undead", "tauren", "gnome",
        "troll", "goblin", "high elf"};
    return race <= kRaceHighElf ? names[race] : "?";
}

// One line of the dry run or the made-bot log: "level 22 female troll mage, Frost (DPS)".
// `.bot make login <name>[,<name>...] [park]` (T7, resuming runs after a restart): the names, split on commas and
// spaces, and the park flag (park, park=1, park=0). Empty: fine; else the reason.
inline std::string ParseLoginList(std::string const& text, std::vector<std::string>& names, bool& park)
{
    names.clear();
    park = false;
    std::string token;
    auto flush = [&]() -> std::string
    {
        if (token.empty())
            return std::string();
        std::string const lower = Lower(token);
        if (lower == "park" || lower == "park=1" || lower == "park=on" || lower == "park=yes")
            park = true;
        else if (lower == "park=0" || lower == "park=off" || lower == "park=no")
            park = false;
        else if (lower.compare(0, 5, "park=") == 0)
            return "park is 1 or 0";
        else if (token.find('=') != std::string::npos)
            return "unknown switch \"" + token + "\" (login takes names and park)";
        else if (std::find(names.begin(), names.end(), token) == names.end())
            names.push_back(token);
        token.clear();
        return std::string();
    };
    for (char c : text)
    {
        if (c == ',' || c == ' ' || c == '\t')
        {
            std::string const error = flush();
            if (!error.empty())
                return error;
            continue;
        }
        token += c;
    }
    std::string const error = flush();
    if (!error.empty())
        return error;
    if (names.empty())
        return "give one or more names, for example .bot make login Aldric,Brena park";
    return std::string();
}

inline std::string Describe(Pick const& p)
{
    uint32_t count = 0;
    HireSpecOption const* options = HireSpecOptions(p.cls, count);
    std::string spec = options && p.specIndex >= 0 && static_cast<uint32_t>(p.specIndex) < count ?
        options[p.specIndex].label : "?";
    return "level " + std::to_string(p.level) + " " + (p.gender == kGenderFemale ? "female " : "male ") +
        RaceName(p.race) + " " + ClassName(p.cls) + ", " + spec;
}

} // namespace BotOrder
} // namespace TortoiseBots
