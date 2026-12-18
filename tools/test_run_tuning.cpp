// RunTuning (runtime/RunTuning.h): a run's own settings, the training ground's genome.
#include "runtime/RunTuning.h"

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
    CHECK(t.cleanPullsToGrow == 3 && t.patrolClear == 1 && t.patrolClearYd == 30 && t.patrolClearWaitS == 90);
    CHECK(t.patrolWaitS == 60 && t.losPull == 1 && t.losStandPastYd == 5 && t.losStandMinUnitYd == 12);
    CHECK(t.losStandMaxWalkYd == 35 && t.restStartHealth == 80 && t.restEndHealth == 90);
    CHECK(t.restStartHealerMana == 50 && t.restEndHealerMana == 80 && t.restStartMana == 35 && t.restEndMana == 60);
    CHECK(t.lightRest == 0 && t.rezHold == 1 && t.pullPlanChat == 1);
    CHECK(t.fightStartHoldS == 4 && t.fightStartMinS == 3 && t.avoidAoePredict == 1 && t.avoidAoePartySide == 1);
    CHECK(t.dpsHealerCasterFirst == 1 && t.protSealBalance == 1 && t.protSealLightHealthPct == 70);
    CHECK(t.protSealWisdomManaPct == 50 && t.protSealWisdomEmergencyPct == 20);
    CHECK(t.paladinJudgementCrusader == 1 && t.paladinBlessingOwners == 1);
    // Every default lies inside its own range and keeps the rules: the JSON of the defaults reads back unchanged.
    RunTuning back;
    std::string err;
    CHECK(RunTuningFromJson(RunTuningToJson(t), back, err) && err.empty() && back == t);
    std::size_t count = 0;
    RunTuningDetail::Fields(count);
    CHECK(count == 33);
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
}

int main()
{
    TestDefaults();
    TestJsonRoundTrip();
    TestPartialAndShapes();
    TestRefusals();
    TestClampAndRepair();
    std::cout << "test_run_tuning: ok\n";
    return 0;
}
