// RunTuning (runtime/RunTuning.h): a run's own settings, the training ground's genome.
#include "runtime/RunTuning.h"
#include "runtime/RunTuningRegistry.h"

#include <cstdlib>
#include <iostream>

using namespace TortoiseBots;

#define CHECK(x) \
    do \
    { \
        if (!(x)) \
        { \
            std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
            std::exit(1); \
        } \
    } while (0)

// The defaults are today's constants and config defaults (the spec's table).
static void TestDefaults()
{
    RunTuning t;
    CHECK(t.peel == 1 && t.pullBudgetStart == 2 && t.pullBudgetMax == 4 && t.pullBudgetLowCap == 2);
    CHECK(t.cleanPullsToGrow == 3 && t.patrolMode == 1 && t.patrolClearYd == 30 && t.patrolClearWaitS == 90);
    CHECK(t.patrolWaitS == 60 && t.losPull == 1 && t.losStandPastYd == 5 && t.losStandMinUnitYd == 12);
    CHECK(t.losStandMaxWalkYd == 35 && t.restStartHealth == 80 && t.restEndHealth == 90);
    CHECK(t.restStartHealerMana == 50 && t.restEndHealerMana == 80 && t.restStartMana == 35 && t.restEndMana == 60);
    CHECK(t.lightRest == 0 && t.rezHold == 1 && t.pullPlanChat == 1);
    CHECK(t.fightStartHoldS == 4 && t.fightStartMinS == 3 && t.avoidAoePredict == 1 && t.avoidAoePartySide == 1);
    CHECK(t.dpsHealerCasterFirst == 1 && t.protSealBalance == 1 && t.protSealLightHealthPct == 70);
    CHECK(t.protSealWisdomManaPct == 50 && t.protSealWisdomEmergencyPct == 20);
    CHECK(t.paladinJudgementCrusader == 1 && t.paladinBlessingOwners == 1);
    CHECK(t.tankHealBias == 10);
    CHECK(t.summonerFirst == 0 && t.estimateSummons == 0);
    CHECK(t.pullClockByHeadway == 0 && t.pullClockHeadwayYd == 2 && t.pullClockWindowS == 3);
    CHECK(t.pullClockCapS == 60 && t.pullClockNearYd == 10 && t.pullClockNearS == 8);
    // Every default lies inside its own range and keeps the rules: the JSON of the defaults reads back unchanged.
    RunTuning back;
    std::string err;
    CHECK(RunTuningFromJson(RunTuningToJson(t), back, err) && err.empty() && back == t);
    std::size_t count = 0;
    RunTuningDetail::Fields(count);
    CHECK(count == 51); // 49 before LOD (cadMidMs, cadFarMs), 35 before H5 (patrolPullMarginYd had not bumped it), 37 before the pull clock, 43 before patrolHoldNearPull, 44 before R-cad
}

static void TestJsonRoundTrip()
{
    RunTuning t;
    t.peel = 0;
    t.pullBudgetMax = 6;
    t.pullBudgetStart = 3;
    t.patrolClearYd = 38;
    t.restStartHealth = 60;
    t.restEndHealth = 85;
    t.fightStartHoldS = 2;
    t.protSealLightHealthPct = 55;
    RunTuning back;
    std::string err;
    CHECK(RunTuningFromJson(RunTuningToJson(t), back, err));
    CHECK(err.empty() && back == t);
    CHECK(RunTuningDiff(t, RunTuning()) ==
        "peel=0, pullBudgetStart=3, pullBudgetMax=6, patrolClearYd=38, restStartHealth=60, restEndHealth=85, "
        "fightStartHoldS=2, protSealLightHealthPct=55");
    CHECK(RunTuningDiff(RunTuning(), RunTuning()).empty());
}

// A missing key keeps the value; booleans and whitespace read; the empty object is the control genome.
static void TestPartialAndShapes()
{
    RunTuning t;
    std::string err;
    CHECK(RunTuningFromJson("{}", t, err) && err.empty() && t == RunTuning());
    CHECK(RunTuningFromJson(" {\n  \"peel\" : false ,\r\n \"lightRest\": true, \"pullBudgetMax\":5 }\n", t, err));
    CHECK(err.empty() && t.peel == 0 && t.lightRest == 1 && t.pullBudgetMax == 5 && t.patrolClearYd == 30);
    // Over a tuning that already differs (FromConfig's): the other fields stay.
    RunTuning cfg;
    cfg.rezHold = 0;
    CHECK(RunTuningFromJson("{\"peel\":0}", cfg, err) && cfg.rezHold == 0 && cfg.peel == 0);
}

// An unknown key and a broken shape are refused, and `out` is left alone.
static void TestRefusals()
{
    RunTuning t;
    t.peel = 0;
    std::string err;
    CHECK(!RunTuningFromJson("{\"peal\":1}", t, err) && err == "unknown key \"peal\"" && t.peel == 0);
    CHECK(!RunTuningFromJson("{\"pullBudgetMax\":5,\"nope\":1}", t, err) && t.pullBudgetMax == 4);
    CHECK(!RunTuningFromJson("", t, err) && err == "not a JSON object");
    CHECK(!RunTuningFromJson("[1]", t, err));
    CHECK(!RunTuningFromJson("{\"peel\":1", t, err) && err == "the object is not closed");
    CHECK(!RunTuningFromJson("{\"peel\":\"yes\"}", t, err));
    CHECK(!RunTuningFromJson("{\"peel\":1.5}", t, err));
    CHECK(!RunTuningFromJson("{\"peel\":1 \"losPull\":1}", t, err));
    CHECK(!RunTuningFromJson("{\"peel\":1} x", t, err) && err == "text after the object");
    CHECK(!RunTuningFromJson("{\"peel\":12345678901}", t, err));
    CHECK(t.peel == 0);
}

// A value out of its range is clamped with a warning and the run still starts; the rules between fields are repaired.
static void TestClampAndRepair()
{
    RunTuning t;
    std::string err;
    CHECK(RunTuningFromJson("{\"pullBudgetMax\":9,\"patrolClearYd\":5,\"peel\":7,\"pullPlanChat\":0}", t, err));
    CHECK(t.pullBudgetMax == 6 && t.patrolClearYd == 20 && t.peel == 1 && t.pullPlanChat == 1);
    CHECK(err == "pullBudgetMax 9 clamped to 6; patrolClearYd 5 clamped to 20; peel 7 clamped to 1; "
        "pullPlanChat 0 clamped to 1");
    // R9c: patrolMode is clamped to the modes this build has; the old key patrolClear still loads (its 0/1 are modes).
    t = RunTuning();
    CHECK(RunTuningFromJson("{\"patrolMode\":9}", t, err) && t.patrolMode == kPatrolModeBuilt);
    CHECK(err == "patrolMode 9 clamped to " + std::to_string(kPatrolModeBuilt));
    t = RunTuning();
    CHECK(RunTuningFromJson("{\"patrolClear\":0}", t, err) && t.patrolMode == 0 && err.empty());
    CHECK(RunTuningToJson(t).find("\"patrolMode\":0") != std::string::npos);
    t = RunTuning();
    CHECK(RunTuningFromJson("{\"cleanPullsToGrow\":-3}", t, err) && t.cleanPullsToGrow == 2);
    CHECK(err == "cleanPullsToGrow -3 clamped to 2");

    // pullBudgetStart never above pullBudgetMax.
    t = RunTuning();
    CHECK(RunTuningFromJson("{\"pullBudgetStart\":3,\"pullBudgetMax\":2}", t, err));
    CHECK(t.pullBudgetStart == 2 && t.pullBudgetMax == 2 && err == "pullBudgetStart lowered to pullBudgetMax 2");

    // An end line at least 10 above its start line: the end goes up ...
    t = RunTuning();
    CHECK(RunTuningFromJson("{\"restStartHealth\":85,\"restEndHealth\":88}", t, err));
    CHECK(t.restStartHealth == 85 && t.restEndHealth == 95);
    CHECK(err == "restEndHealth raised to 95 (10 above restStartHealth)");
    // ... and at the end's top the start comes down.
    t = RunTuning();
    CHECK(RunTuningFromJson("{\"restStartMana\":50,\"restEndMana\":90}", t, err) && err.empty());
    t = RunTuning();
    CHECK(RunTuningFromJson("{\"restStartHealerMana\":60,\"restEndHealerMana\":60}", t, err));
    CHECK(t.restStartHealerMana == 60 && t.restEndHealerMana == 70);
    RunTuning top;
    top.restStartMana = 85; // outside a genome's range, as a config could set it
    top.restEndMana = 90;
    std::string warnings;
    RepairRunTuning(top, warnings);
    CHECK(top.restEndMana == 90 && top.restStartMana == 80);
    CHECK(warnings == "restStartMana lowered to 80 (10 below restEndMana 90)");

    // The seal's emergency line stays 10 under the Wisdom line: 30 with 30 becomes 20; 20 with 30 is kept.
    t = RunTuning();
    CHECK(RunTuningFromJson("{\"protSealWisdomEmergencyPct\":30,\"protSealWisdomManaPct\":30}", t, err));
    CHECK(t.protSealWisdomEmergencyPct == 20 && t.protSealWisdomManaPct == 30);
    CHECK(err == "protSealWisdomEmergencyPct lowered to 20 (10 below protSealWisdomManaPct)");
    t = RunTuning();
    CHECK(RunTuningFromJson("{\"protSealWisdomEmergencyPct\":20,\"protSealWisdomManaPct\":30}", t, err) && err.empty());
    CHECK(t.protSealWisdomEmergencyPct == 20);
}

// The registry: a bound bot reads its run's tuning; an unbound one, and every bot after the unbind, the global one.
static void TestRegistry()
{
    namespace Registry = RunTuningRegistry;
    RunTuning global;
    global.rezHold = 0; // stands for the config's
    CHECK(Registry::Find(11) == nullptr && Registry::Snapshot()->empty());
    CHECK(Registry::For(11, global) == global);

    auto genomeA = std::make_shared<const RunTuning>([] { RunTuning t; t.protSealBalance = 0; return t; }());
    auto genomeB = std::make_shared<const RunTuning>([] { RunTuning t; t.fightStartHoldS = 6; return t; }());
    auto map = std::make_shared<Registry::Map>();
    (*map)[11] = genomeA;
    (*map)[12] = genomeA;
    (*map)[21] = genomeB;
    Registry::Replace(map);
    CHECK(Registry::For(11, global).protSealBalance == 0 && Registry::For(12, global).protSealBalance == 0);
    CHECK(Registry::For(21, global).fightStartHoldS == 6 && Registry::For(21, global).protSealBalance == 1);
    CHECK(Registry::For(99, global) == global); // not in a genome run
    // A reader's snapshot outlives the swap.
    std::shared_ptr<const Registry::Map> const held = Registry::Snapshot();
    CHECK(held->size() == 3);

    // Same: by bot and by tuning object.
    Registry::Map same = *map;
    CHECK(Registry::Same(same, *held));
    same[12] = genomeB;
    CHECK(!Registry::Same(same, *held));
    same.erase(12);
    CHECK(!Registry::Same(same, *held));

    // Unbind run A: its bots read the global tuning again; run B's bot keeps its own.
    auto next = std::make_shared<Registry::Map>();
    (*next)[21] = genomeB;
    Registry::Replace(next);
    CHECK(Registry::For(11, global) == global && Registry::For(21, global).fightStartHoldS == 6);
    CHECK(held->at(11) == genomeA); // the old snapshot is still whole
    Registry::Replace(std::make_shared<Registry::Map>());
    CHECK(Registry::Find(21) == nullptr && Registry::For(21, global) == global);
    Registry::Replace(nullptr);
    CHECK(Registry::Find(21) == nullptr && Registry::Snapshot()->empty());
}

static void TestTakeTune()
{
    TuneArgs a = TakeTune("deadmines tune=12 speed=2");
    CHECK(a.given && a.ok && a.id == 12 && a.rest == "deadmines speed=2");
    a = TakeTune("  deadmines   from step 4 ");
    CHECK(!a.given && a.ok && a.id == 0 && a.rest == "deadmines from step 4");
    a = TakeTune("TUNE=7 deadmines");
    CHECK(a.given && a.ok && a.id == 7 && a.rest == "deadmines");
    CHECK(!TakeTune("deadmines tune=").ok);
    CHECK(!TakeTune("deadmines tune=0").ok);
    CHECK(!TakeTune("deadmines tune=x1").ok);
    CHECK(!TakeTune("deadmines tune=-3").ok);
    CHECK(!TakeTune("deadmines tune=1234567890").ok);
    a = TakeTune("tune=1 deadmines tune=2");
    CHECK(a.given && !a.ok && a.rest == "deadmines");
    CHECK(TakeTune("deadmines tuner=3").rest == "deadmines tuner=3");
}

int main()
{
    TestDefaults();
    TestJsonRoundTrip();
    TestPartialAndShapes();
    TestRefusals();
    TestClampAndRepair();
    TestRegistry();
    TestTakeTune();
    std::cout << "test_run_tuning: ok\n";
    return 0;
}
