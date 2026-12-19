#pragma once

// RunTuning: the settings one dungeon run may carry of its own (a "genome" of the training ground,
// 01 Tasks/Bot module - training ground (evolving run parameters).md, stage 4). Until now every one of them was
// global: a switch in the config or a constexpr in a policy header, the same for every group on the server.
//
// Two kinds of field:
//  - R (run leader): read by the run's tick. DungeonRunSlot holds the run's tuning and ReadRunFacts copies these into
//    DungeonRun::Facts (commands/Commander.cpp).
//  - B (bot level): read by each bot's own AI on the bot think threads, through RunTuningRegistry::For(bot)
//    (runtime/RunTuningRegistry.h).
//
// This header is pure (no core, no config): the defaults are today's constants and config defaults,
// runtime/RunTuningConfig.h overlays the live config's switches (FromConfig), and FromJson overlays a genome's JSON.
// Every value is an integer; a switch is 0 or 1. tools/test_run_tuning.cpp.

#include <cstdint>
#include <cstdlib>
#include <string>

namespace TortoiseBots
{

// The patrol modes (R9c, DungeonRun::PatrolClearHolder; "Dungeon run - pull tactics" section 7): what a plain pull
// row does about another patrol near its pull. 0: pull at once; 1: wait for it to walk off (the old patrolClear on);
// 2: pull the patrol first; 3: pull the pack back to a cleared spot; 4: clear the patrol's path. The genome's
// patrolMode is clamped to the highest mode this build has (logged at startup: "patrol modes built 0-N").
constexpr std::uint32_t kPatrolModeBuilt = 2;

struct RunTuning
{
    // --- R: the run leader ---
    std::uint32_t peel = 1;                 // AiPlayerbot.DungeonRunPeel
    std::uint32_t pullBudgetStart = 2;      // DungeonRun::kPullBudgetStart
    std::uint32_t pullBudgetMax = 4;        // AiPlayerbot.DungeonRunPullBudgetMax
    std::uint32_t pullBudgetLowCap = 2;     // DungeonRun::kPullBudgetLowCap
    std::uint32_t cleanPullsToGrow = 3;     // DungeonRun::kCleanPullsToGrow
    std::uint32_t patrolMode = 1;           // AiPlayerbot.DungeonRunPatrolMode (kPatrolModeBuilt; was patrolClear 0/1)
    std::uint32_t patrolClearYd = 30;       // DungeonRun::kPatrolClearYd
    std::uint32_t patrolClearWaitS = 90;    // DungeonRun::kPatrolClearWaitMs
    std::uint32_t patrolWaitS = 60;         // DungeonRun::kPatrolWaitMs
    std::uint32_t patrolPullMarginYd = 2;   // patrol mode 2: past the core's assist radius (Facts::patrolPullMarginYd)
    std::uint32_t losPull = 1;              // AiPlayerbot.DungeonRunLosPull
    std::uint32_t losStandPastYd = 5;       // DungeonRun::kLosStandPastYd
    std::uint32_t losStandMinUnitYd = 12;   // DungeonRun::kLosStandMinUnitYd
    std::uint32_t losStandMaxWalkYd = 35;   // DungeonRun::kLosStandMaxWalkYd
    std::uint32_t restStartHealth = 80;     // DungeonRun::RestLines
    std::uint32_t restEndHealth = 90;
    std::uint32_t restStartHealerMana = 50;
    std::uint32_t restEndHealerMana = 80;
    std::uint32_t restStartMana = 35;
    std::uint32_t restEndMana = 60;
    std::uint32_t lightRest = 0;            // AiPlayerbot.DungeonRunLightRest
    std::uint32_t rezHold = 1;              // AiPlayerbot.DungeonRunRezHold
    std::uint32_t pullPlanChat = 1;         // AiPlayerbot.DungeonRunPullPlanChat (fixed: it changes no behaviour)
    // --- B: each bot's own AI ---
    std::uint32_t fightStartHoldS = 4;      // kFightStartHoldSeconds (PullJoinWindowPolicy.h)
    std::uint32_t fightStartMinS = 3;       // kFightStartMinSeconds
    std::uint32_t avoidAoePredict = 1;
    std::uint32_t avoidAoePartySide = 1;
    std::uint32_t dpsHealerCasterFirst = 1;
    std::uint32_t protSealBalance = 1;
    std::uint32_t protSealLightHealthPct = 70;
    std::uint32_t protSealWisdomManaPct = 50;
    std::uint32_t protSealWisdomEmergencyPct = 20;
    std::uint32_t paladinJudgementCrusader = 1;
    std::uint32_t paladinBlessingOwners = 1;
    std::uint32_t tankHealBias = 10;        // HealingBands::tankBias (AiPlayerbot.DungeonRunTankHealBias)
    // --- H5 / H2 (pull tactics s8): the one summoner fact (ai::IsSummoner) ---
    std::uint32_t summonerFirst = 0;        // AiPlayerbot.DungeonRunSummonerFirst: healer > summoner > caster > rest
    std::uint32_t estimateSummons = 0;      // AiPlayerbot.DungeonRunEstimateSummons: a pull's summoners add their summons
    // --- the pull clock by headway (pull tactics s9 rung 4; DungeonRun::PullClockStep) ---
    std::uint32_t pullClockByHeadway = 0;   // AiPlayerbot.DungeonRunPullClockByHeadway
    std::uint32_t pullClockHeadwayYd = 2;   // closing this much ...
    std::uint32_t pullClockWindowS = 3;     // ... within this long starts the no-fight clock again
    std::uint32_t pullClockCapS = 60;       // the hard cap from the pull out
    std::uint32_t pullClockNearYd = 10;     // melee reach (~5 yd edge to edge) + 5 ...
    std::uint32_t pullClockNearS = 8;       // ... with no fight this long: the try is spent
    // --- the patrol hold near the pull (DungeonRun::PatrolClearHolder) ---
    std::uint32_t patrolHoldNearPull = 0;   // AiPlayerbot.DungeonRunPatrolHoldNearPull
    // --- R-cad C-1, the think cadence (runtime/Cadence.h): the floor of the next-think delay per state, 0 = today ---
    std::uint32_t cadCombatMs = 0;          // AiPlayerbot.CadenceCombatMs (today: ReactDelay / the GCD)
    std::uint32_t cadRunMs = 0;             // AiPlayerbot.CadenceRunMs (a run member out of combat)
    std::uint32_t cadTravelMs = 0;          // AiPlayerbot.CadenceTravelMs (moving or on a taxi, no run)
    std::uint32_t cadIdleMs = 0;            // AiPlayerbot.CadenceIdleMs (today: PassiveDelay when inactive)
    std::uint32_t cadJitterPct = 0;         // AiPlayerbot.CadenceJitterPct: a random 0..N% of the floor added
    std::uint32_t cadMidMs = 0;             // AiPlayerbot.CadenceMidMs: LOD, a mid-band bot's travel/idle floor (not runs)
    std::uint32_t cadFarMs = 0;             // AiPlayerbot.CadenceFarMs: LOD, a far-band bot's travel/idle floor (not runs)
};

namespace RunTuningDetail
{

struct Field
{
    const char* key;
    std::uint32_t RunTuning::* member;
    std::uint32_t lo, hi; // a genome's value is clamped into [lo, hi]
};

// The genome's fields (version 1), with the range a genome may give each.
inline const Field* Fields(std::size_t& count)
{
    static const Field kFields[] = {
        {"peel", &RunTuning::peel, 0, 1},
        {"pullBudgetStart", &RunTuning::pullBudgetStart, 1, 3},
        {"pullBudgetMax", &RunTuning::pullBudgetMax, 2, 6},
        {"pullBudgetLowCap", &RunTuning::pullBudgetLowCap, 1, 3},
        {"cleanPullsToGrow", &RunTuning::cleanPullsToGrow, 2, 5},
        {"patrolMode", &RunTuning::patrolMode, 0, kPatrolModeBuilt},
        {"patrolClearYd", &RunTuning::patrolClearYd, 20, 40},
        {"patrolClearWaitS", &RunTuning::patrolClearWaitS, 30, 150},
        {"patrolWaitS", &RunTuning::patrolWaitS, 30, 180},
        {"patrolPullMarginYd", &RunTuning::patrolPullMarginYd, 0, 8},
        {"losPull", &RunTuning::losPull, 0, 1},
        {"losStandPastYd", &RunTuning::losStandPastYd, 3, 8},
        {"losStandMinUnitYd", &RunTuning::losStandMinUnitYd, 8, 16},
        {"losStandMaxWalkYd", &RunTuning::losStandMaxWalkYd, 25, 45},
        {"restStartHealth", &RunTuning::restStartHealth, 50, 85},
        {"restEndHealth", &RunTuning::restEndHealth, 75, 100},
        {"restStartHealerMana", &RunTuning::restStartHealerMana, 30, 60},
        {"restEndHealerMana", &RunTuning::restEndHealerMana, 60, 100},
        {"restStartMana", &RunTuning::restStartMana, 20, 50},
        {"restEndMana", &RunTuning::restEndMana, 45, 90},
        {"lightRest", &RunTuning::lightRest, 0, 1},
        {"rezHold", &RunTuning::rezHold, 0, 1},
        {"pullPlanChat", &RunTuning::pullPlanChat, 1, 1},
        {"fightStartHoldS", &RunTuning::fightStartHoldS, 2, 6},
        {"fightStartMinS", &RunTuning::fightStartMinS, 1, 4},
        {"avoidAoePredict", &RunTuning::avoidAoePredict, 0, 1},
        {"avoidAoePartySide", &RunTuning::avoidAoePartySide, 0, 1},
        {"dpsHealerCasterFirst", &RunTuning::dpsHealerCasterFirst, 0, 1},
        {"protSealBalance", &RunTuning::protSealBalance, 0, 1},
        {"protSealLightHealthPct", &RunTuning::protSealLightHealthPct, 50, 85},
        {"protSealWisdomManaPct", &RunTuning::protSealWisdomManaPct, 30, 60},
        {"protSealWisdomEmergencyPct", &RunTuning::protSealWisdomEmergencyPct, 10, 30},
        {"paladinJudgementCrusader", &RunTuning::paladinJudgementCrusader, 0, 1},
        {"paladinBlessingOwners", &RunTuning::paladinBlessingOwners, 0, 1},
        {"tankHealBias", &RunTuning::tankHealBias, 0, 30},
        {"summonerFirst", &RunTuning::summonerFirst, 0, 1},
        {"estimateSummons", &RunTuning::estimateSummons, 0, 1},
        {"pullClockByHeadway", &RunTuning::pullClockByHeadway, 0, 1},
        {"pullClockHeadwayYd", &RunTuning::pullClockHeadwayYd, 1, 4},
        {"pullClockWindowS", &RunTuning::pullClockWindowS, 2, 6},
        {"pullClockCapS", &RunTuning::pullClockCapS, 30, 90},
        {"pullClockNearYd", &RunTuning::pullClockNearYd, 7, 15},
        {"pullClockNearS", &RunTuning::pullClockNearS, 5, 15},
        {"patrolHoldNearPull", &RunTuning::patrolHoldNearPull, 0, 1},
        {"cadCombatMs", &RunTuning::cadCombatMs, 0, 1000},
        {"cadRunMs", &RunTuning::cadRunMs, 0, 3000},
        {"cadTravelMs", &RunTuning::cadTravelMs, 0, 3000},
        {"cadIdleMs", &RunTuning::cadIdleMs, 0, 10000},
        {"cadJitterPct", &RunTuning::cadJitterPct, 0, 50},
        {"cadMidMs", &RunTuning::cadMidMs, 0, 10000},
        {"cadFarMs", &RunTuning::cadFarMs, 0, 30000},
    };
    count = sizeof(kFields) / sizeof(kFields[0]);
    return kFields;
}

inline const Field* FindField(const std::string& key)
{
    // The old boolean's key (genomes stored before R9c): its 0/1 are patrol modes 0 and 1.
    if (key == "patrolClear")
        return FindField("patrolMode");
    std::size_t count = 0;
    const Field* fields = Fields(count);
    for (std::size_t i = 0; i < count; ++i)
        if (key == fields[i].key)
            return &fields[i];
    return nullptr;
}

inline void Warn(std::string& warnings, const std::string& text)
{
    if (!warnings.empty())
        warnings += "; ";
    warnings += text;
}

inline void SkipSpace(const std::string& s, std::size_t& i)
{
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n'))
        ++i;
}

// An end line at least 10 above its start line (the spec's rule): the end goes up; at its range's top the start
// comes down instead.
inline void RepairLines(RunTuning& t, std::uint32_t RunTuning::* start, std::uint32_t RunTuning::* end,
    const char* startKey, const char* endKey, std::string& warnings)
{
    if (t.*end >= t.*start + 10)
        return;
    const Field* const endField = FindField(endKey);
    std::uint32_t const want = t.*start + 10;
    if (endField && want <= endField->hi)
    {
        Warn(warnings, std::string(endKey) + " raised to " + std::to_string(want) + " (10 above " + startKey + ")");
        t.*end = want;
        return;
    }
    std::uint32_t const top = endField ? endField->hi : t.*end;
    t.*end = top;
    t.*start = top - 10;
    Warn(warnings, std::string(startKey) + " lowered to " + std::to_string(t.*start) + " (10 below " + endKey + " " +
        std::to_string(top) + ")");
}

} // namespace RunTuningDetail

// The rules between fields. Each repair is noted in `warnings`.
inline void RepairRunTuning(RunTuning& t, std::string& warnings)
{
    using namespace RunTuningDetail;
    if (t.pullBudgetStart > t.pullBudgetMax)
    {
        Warn(warnings, "pullBudgetStart lowered to pullBudgetMax " + std::to_string(t.pullBudgetMax));
        t.pullBudgetStart = t.pullBudgetMax;
    }
    RepairLines(t, &RunTuning::restStartHealth, &RunTuning::restEndHealth, "restStartHealth", "restEndHealth", warnings);
    RepairLines(t, &RunTuning::restStartHealerMana, &RunTuning::restEndHealerMana, "restStartHealerMana",
        "restEndHealerMana", warnings);
    RepairLines(t, &RunTuning::restStartMana, &RunTuning::restEndMana, "restStartMana", "restEndMana", warnings);
    // The prot seal's emergency line releases 10 above itself (JudgementUpkeepPolicy.h
    // kProtSealEmergencyLeaveMarginPct): kept at least 10 under the Wisdom line, or the pick flips between ticks at
    // one mana value (wow's review of 0284b38cc). The emergency line comes down.
    if (t.protSealWisdomEmergencyPct + 10 > t.protSealWisdomManaPct)
    {
        std::uint32_t const lowered = t.protSealWisdomManaPct >= 10 ? t.protSealWisdomManaPct - 10 : 0;
        Warn(warnings, "protSealWisdomEmergencyPct lowered to " + std::to_string(lowered) +
            " (10 below protSealWisdomManaPct)");
        t.protSealWisdomEmergencyPct = lowered;
    }
}

// A genome's JSON over `out` (the caller starts it from the defaults or from FromConfig): one flat object of
// "key": integer | true | false. A key that is no field is an error (it catches typos) and so is anything that is not
// that shape: false, `err` says why, `out` is left as it was. A missing key keeps `out`'s value. A value outside its
// range is clamped and the rules between fields are repaired: true, with each change noted in `err` as a warning.
inline bool RunTuningFromJson(const std::string& json, RunTuning& out, std::string& err)
{
    using namespace RunTuningDetail;
    err.clear();
    RunTuning t = out;
    std::string warnings;
    std::size_t i = 0;
    SkipSpace(json, i);
    if (i >= json.size() || json[i] != '{')
    {
        err = "not a JSON object";
        return false;
    }
    ++i;
    SkipSpace(json, i);
    bool first = true;
    while (i < json.size() && json[i] != '}')
    {
        if (!first)
        {
            if (json[i] != ',')
            {
                err = "expected ',' at character " + std::to_string(i);
                return false;
            }
            ++i;
            SkipSpace(json, i);
        }
        first = false;
        if (i >= json.size() || json[i] != '"')
        {
            err = "expected a key at character " + std::to_string(i);
            return false;
        }
        std::size_t const keyEnd = json.find('"', i + 1);
        if (keyEnd == std::string::npos)
        {
            err = "unterminated key";
            return false;
        }
        std::string const key = json.substr(i + 1, keyEnd - i - 1);
        i = keyEnd + 1;
        SkipSpace(json, i);
        if (i >= json.size() || json[i] != ':')
        {
            err = "expected ':' after \"" + key + "\"";
            return false;
        }
        ++i;
        SkipSpace(json, i);
        long long value = 0;
        if (json.compare(i, 4, "true") == 0)
        {
            value = 1;
            i += 4;
        }
        else if (json.compare(i, 5, "false") == 0)
        {
            value = 0;
            i += 5;
        }
        else
        {
            std::size_t j = i;
            if (j < json.size() && json[j] == '-')
                ++j;
            std::size_t const digits = j;
            while (j < json.size() && json[j] >= '0' && json[j] <= '9')
                ++j;
            if (j == digits || j - digits > 9)
            {
                err = "\"" + key + "\": expected an integer, true or false";
                return false;
            }
            value = std::atoll(json.substr(i, j - i).c_str());
            i = j;
        }
        const Field* const field = FindField(key);
        if (!field)
        {
            err = "unknown key \"" + key + "\"";
            return false;
        }
        long long clamped = value;
        if (clamped < static_cast<long long>(field->lo))
            clamped = field->lo;
        if (clamped > static_cast<long long>(field->hi))
            clamped = field->hi;
        if (clamped != value)
            Warn(warnings, key + " " + std::to_string(value) + " clamped to " + std::to_string(clamped));
        t.*(field->member) = static_cast<std::uint32_t>(clamped);
        SkipSpace(json, i);
    }
    if (i >= json.size())
    {
        err = "the object is not closed";
        return false;
    }
    ++i;
    SkipSpace(json, i);
    if (i != json.size())
    {
        err = "text after the object";
        return false;
    }
    RepairRunTuning(t, warnings);
    out = t;
    err = warnings;
    return true;
}

// Every field, in the table's order: FromJson reads it back to the same tuning.
inline std::string RunTuningToJson(const RunTuning& t)
{
    std::size_t count = 0;
    const RunTuningDetail::Field* fields = RunTuningDetail::Fields(count);
    std::string out = "{";
    for (std::size_t i = 0; i < count; ++i)
        out += std::string(i ? "," : "") + "\"" + fields[i].key + "\":" + std::to_string(t.*(fields[i].member));
    return out + "}";
}

// The fields of `t` that differ from `base`, as "key=value, key=value" ("" when none): the bind line.
inline std::string RunTuningDiff(const RunTuning& t, const RunTuning& base)
{
    std::size_t count = 0;
    const RunTuningDetail::Field* fields = RunTuningDetail::Fields(count);
    std::string out;
    for (std::size_t i = 0; i < count; ++i)
        if (t.*(fields[i].member) != base.*(fields[i].member))
            out += std::string(out.empty() ? "" : ", ") + fields[i].key + "=" + std::to_string(t.*(fields[i].member));
    return out;
}

inline bool operator==(const RunTuning& a, const RunTuning& b)
{
    return RunTuningDiff(a, b).empty();
}

// `.bot run ... start <plan> ... tune=<id>`: takes the one `tune=` word out of the start's words (any place, any case).
// given: the word was there; ok false: its value is not a whole number 1 to 999999999, or a second `tune=` came.
// rest: the other words, single-spaced, as they were.
struct TuneArgs
{
    bool given = false;
    bool ok = true;
    std::uint32_t id = 0;
    std::string rest;
};

inline TuneArgs TakeTune(const std::string& arg)
{
    TuneArgs out;
    std::size_t i = 0;
    while (i < arg.size())
    {
        while (i < arg.size() && (arg[i] == ' ' || arg[i] == '	'))
            ++i;
        std::size_t const begin = i;
        while (i < arg.size() && arg[i] != ' ' && arg[i] != '	')
            ++i;
        if (i == begin)
            break;
        std::string const word = arg.substr(begin, i - begin);
        bool const tune = word.size() >= 5 && (word[0] == 't' || word[0] == 'T') && (word[1] == 'u' || word[1] == 'U') &&
            (word[2] == 'n' || word[2] == 'N') && (word[3] == 'e' || word[3] == 'E') && word[4] == '=';
        if (!tune)
        {
            out.rest += (out.rest.empty() ? "" : " ") + word;
            continue;
        }
        if (out.given)
        {
            out.ok = false;
            continue;
        }
        out.given = true;
        std::string const v = word.substr(5);
        bool digits = !v.empty() && v.size() <= 9;
        for (char c : v)
            digits = digits && c >= '0' && c <= '9';
        out.id = digits ? static_cast<std::uint32_t>(std::atol(v.c_str())) : 0;
        if (!out.id)
            out.ok = false;
    }
    return out;
}

} // namespace TortoiseBots
