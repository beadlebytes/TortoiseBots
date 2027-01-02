"""AiPlayerbot.RpgRelevanceCache: the rpg target pick may build its rpg trigger
list once per pick (BuildRpgRelevanceNodes) instead of once per candidate
(getMaxRelevance). The cache is exact only if:
- the list is built the same way as getMaxRelevance (same strategy filter, same
  trigger lookups and handler reads);
- the per-target pass asks the best first and stops at the first that fires, which
  is the highest relevance that fires, as in the old loop, on the same scale;
- no trigger has handlers that depend on state (Trigger::getHandlers is never
  overridden).
The switch is off by default, read at its use site and documented. Mode 2 is a
shadow compare (RPGCACHE) that never changes the pick."""
import pathlib
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
PB = ROOT / "ai" / "playerbot"
CPP = (PB / "strategy" / "actions" / "ChooseRpgTargetAction.cpp").read_text(encoding="utf-8")
HDR = (PB / "strategy" / "actions" / "ChooseRpgTargetAction.h").read_text(encoding="utf-8")
CONFIG_H = (PB / "PlayerbotAIConfig.h").read_text(encoding="utf-8")
CONF = (ROOT / "conf" / "tortoise_bots.conf.dist").read_text(encoding="utf-8")
DOCS = (ROOT / "docs" / "server" / "settings" / "performance.md").read_text(encoding="utf-8")

KEY = "AiPlayerbot.RpgRelevanceCache"


def strip_comments(text):
    return "\n".join(line.split("//", 1)[0].rstrip() for line in text.splitlines())


def body(text, start, end="\n}\n"):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


SRC = strip_comments(CPP)
OLD = body(SRC, "float ChooseRpgTargetAction::getMaxRelevance(GuidPosition guidP)")
BUILD = body(SRC, "ChooseRpgTargetAction::BuildRpgRelevanceNodes()")
CACHED = body(SRC, "float ChooseRpgTargetAction::getMaxRelevanceCached(")
TARGETS = body(SRC, "std::unordered_map<ObjectGuid, float> ChooseRpgTargetAction::GetTargets(")

COMPARE = body(SRC, "void ChooseRpgTargetAction::CompareRelevance(")


def squash(text):
    return re.sub(r"\s+", " ", text)


class BuildMatchesOldTest(unittest.TestCase):
    def test_same_strategy_filter_and_trigger_lookup(self):
        for line in ("ai->GetAiObjectContext()->GetSupportedStrategies(strategies);",
                     'if (strategy.find("rpg") == std::string::npos)',
                     "if (!ai->HasStrategy(strategy, BotState::BOT_STATE_NON_COMBAT))",
                     "->InitTriggers(triggerNodes, BotState::BOT_STATE_NON_COMBAT);",
                     "context->GetTrigger(triggerNode->GetName());",
                     "triggerNode->setTrigger(trigger);",
                     "triggerNode->GetHandlers();",
                     "dynamic_cast<RpgEnabled*>(action)",
                     "dynamic_cast<RpgSubAction*>(action)",
                     "NextAction::destroy(nextActions);"):
            self.assertIn(line, OLD, line)
            self.assertIn(line, BUILD, line)

    def test_skips_missing_triggers_and_drops_only_relevance_above_two(self):
        self.assertIn("if (!trigger)", BUILD)
        self.assertIn("if (relevance > 2.0f)", BUILD)
        self.assertIn("triggerNode->GetFirstRelevance() > 2.0f", OLD)

    def test_frees_the_trigger_nodes(self):
        self.assertIn("delete triggerNode;", BUILD)
        self.assertIn("triggerNodes.clear();", BUILD)

    def test_handlers_never_depend_on_state(self):
        # The cache reads each node's handlers once per pick. That is only exact while
        # no trigger overrides getHandlers (TriggerNode merges it in).
        overrides = []
        for path in PB.rglob("*.h"):
            if path.name == "Trigger.h":
                continue
            if re.search(r"NextAction\*\*\s+getHandlers\s*\(\s*\)", path.read_text(encoding="utf-8", errors="replace")):
                overrides.append(str(path))
        self.assertEqual(overrides, [])


class CachedPassMatchesOldTest(unittest.TestCase):
    def test_best_first_and_the_first_that_fires_wins(self):
        self.assertIn("< maxRelevance", OLD)
        self.assertIn("return a.relevance > b.relevance;", BUILD)
        self.assertIn("std::stable_sort(nodes.begin(), nodes.end(),", BUILD)
        self.assertIn("if (node.isRpg) nodes.push_back(std::move(node));", squash(BUILD))
        loop = CACHED[CACHED.index("node.trigger->IsActive()"):]
        self.assertLess(loop.index("maxRelevance = node.relevance;"), loop.index("break;"))
        self.assertIn("if (!trigger->IsActive())", OLD)
        self.assertIn("for (RpgRelevanceNode const& node : nodes)", CACHED)

    def test_same_reason_rules(self):
        self.assertIn("rgpActionReason[guidP] = subAction->GetRpgActionName();", OLD)
        self.assertIn("std::string& reason = rgpActionReason[guidP]; if (node.lastSubAction) "
                      "reason = node.lastSubAction->GetRpgActionName(); if (reason.empty()) reason = node.triggerName;",
                      squash(CACHED))
        # The name is asked after the candidate is the rpg target (the craft sub action reads it).
        self.assertLess(CACHED.index('SET_AI_VALUE(GuidPosition, "rpg target", guidP);'),
                        CACHED.index("GetRpgActionName()"))
        self.assertIn("rgpActionReason[guidP] = triggerNode->GetName();", OLD)

    def test_last_sub_action_wins_like_the_old_loop(self):
        # The old loop overwrote the reason for every sub action; the node keeps the last.
        self.assertIn("node.lastSubAction = subAction;", BUILD)
        # Never named at build time: a name can depend on the rpg target (crafting at/near).
        self.assertNotIn("GetRpgActionName", BUILD)

    def test_swaps_and_restores_rpg_target_and_same_scale(self):
        for line in ('GuidPosition currentRpgTarget = AI_VALUE(GuidPosition, "rpg target");',
                     'SET_AI_VALUE(GuidPosition, "rpg target", guidP);',
                     'SET_AI_VALUE(GuidPosition, "rpg target", currentRpgTarget);',
                     "return floor((maxRelevance - 1.0) * 1000.0f);"):
            tight = line.replace(", ", ",")
            self.assertIn(tight, squash(OLD).replace(", ", ","), line)
            self.assertIn(tight, squash(CACHED).replace(", ", ","), line)


class SwitchTest(unittest.TestCase):
    def test_mode_zero_is_the_old_path(self):
        self.assertIn("if (relevanceCacheMode == 0) relevance = getMaxRelevance(guidP);", squash(TARGETS))

    def test_built_once_per_pick(self):
        self.assertIn("std::vector<RpgRelevanceNode> relevanceNodes;", TARGETS)
        self.assertLess(TARGETS.index("bool relevanceNodesBuilt = false;"), TARGETS.index("for (auto& guid : targetList)"))
        self.assertEqual(TARGETS.count("BuildRpgRelevanceNodes()"), 1)
        self.assertIn("if (!relevanceNodesBuilt)", TARGETS)

    def test_profiled(self):
        self.assertIn('"rpg relevance build"', TARGETS)
        self.assertIn('"rpg relevance eval"', TARGETS)

    def test_profiled_per_trigger(self):
        # The slot is resolved at build, only while the profile runs (the profiling thread's table).
        self.assertIn('if (ai::turnprof::Active()) node.profSlot = ai::turnprof::Resolve('
                      'ai::turnprof::KIND_SECTION, "rpg eval " + node.triggerName);', squash(BUILD))
        self.assertIn("uint16_t profSlot = 0;", HDR)
        # Each node's work for a target is timed around IsActive and the reason.
        start = CACHED.index("NodeProfile const profile(node.profSlot);")
        self.assertLess(start, CACHED.index("node.trigger->IsActive()"))
        self.assertIn("~NodeProfile() { if (entered) ai::turnprof::Leave(); }", CACHED)
        self.assertIn("slot && ai::turnprof::Active() && ai::turnprof::Enter(slot)", CACHED)
        self.assertIn("rpg eval <trigger>", DOCS)

    def test_shadow_compares_only_and_has_a_control(self):
        self.assertIn("constexpr uint32 kRpgCacheShadowEvery = 20;", SRC)
        self.assertEqual(TARGETS.count("% kRpgCacheShadowEvery == 0"), 2)
        self.assertIn("CompareRelevance(guidP, relevanceNodes);", TARGETS)
        self.assertNotIn("= CompareRelevance(", TARGETS)
        # The old way runs twice, with the pick closed, and everybody's roll is won.
        self.assertEqual(COMPARE.count("return getMaxRelevance(guidP);"), 2)
        self.assertLess(COMPARE.index("WonItemRoll won(ai);"), COMPARE.index("getMaxRelevanceCached(guidP, nodes)"))
        self.assertLess(COMPARE.index("TargetPick const closed(nullptr);"), COMPARE.index("return getMaxRelevance(guidP);"))
        for line in ("RPGCACHE differ", "RPGCACHE summary"):
            self.assertIn(line, COMPARE)
        # What the bot had is put back.
        self.assertIn("rgpActionReason[guidP] = reason;", COMPARE)
        self.assertLess(COMPARE.index("bot->GetSelectionGuid()"), COMPARE.index("WonItemRoll won(ai);"))
        self.assertLess(COMPARE.index("oldAgain = run("), COMPARE.index("bot->SetSelectionGuid(selected);"))
        for count in ("sampled", "differ", "oldSelfDiffer", "itemUsable", "botsSampled", "botsYes", "botsDiffer"):
            self.assertIn("std::atomic<uint32> %s{ 0 };" % count, SRC)
            self.assertIn(count + "=%u", COMPARE)
            self.assertIn("`%s`" % count, DOCS)

    def test_bots_counted_like_the_old_question(self):
        old, new = body(SRC, "bool ChooseRpgTargetAction::HasSameTarget("), body(SRC, "ChooseRpgTargetAction::CountBotsByTarget(")
        for part in ("sObjectMgr.GetPlayer(", "ai->IsSafe(player)", "GetAI(player)", "AllowActivity(GRIND_ACTIVITY)", "PAI_VALUE(GuidPosition"):
            self.assertIn(part, old)
            self.assertIn(part, new)
        self.assertIn("num >= max", old)
        self.assertIn("CountBotsByTarget(possiblePlayers); }) >= most;", TARGETS)
        self.assertIn("else if (!ai->HasRealPlayerMaster())", TARGETS)
        self.assertEqual(TARGETS.count("urand(5, 15)"), 1)

    def test_mode_zero_opens_no_pick(self):
        self.assertIn("cheaplookups::TargetPick pick(relevanceCacheMode ? ai : nullptr);", TARGETS)

    def test_stops_before_the_position_is_looked_up(self):
        stop = TARGETS.index("if ((stopped || checked >= maxCheck) && !isTravelTarget)")
        self.assertLess(TARGETS.index("StopScoring(yields, scored)"), stop)
        self.assertLess(stop, TARGETS.index("GuidPosition guidP(guid, bot->GetMapId(), bot->GetInstanceId());"))

    def test_read_at_use_site_default_off(self):
        reader = body(SRC, "static int RpgRelevanceCacheMode()")
        self.assertIn('FindConfigEntries("RpgRelevanceCache")', reader)
        self.assertIn('sConfig.GetStringDefault("AiPlayerbot.RpgRelevanceCache", "0")', reader)
        self.assertIn("read > 2 ? 2 : read", reader)
        self.assertNotIn("RpgRelevanceCache", CONFIG_H)

    def test_documented(self):
        self.assertIn("# " + KEY + " = 0", CONF)
        self.assertIn("### `" + KEY + "`", DOCS)
        self.assertIn("oldSelfDiffer", DOCS)


class PolicyProgramTest(unittest.TestCase):
    @unittest.skipUnless(shutil.which("g++"), "g++ unavailable")
    def test_cheap_lookups_program(self):
        with tempfile.TemporaryDirectory() as folder:
            exe = pathlib.Path(folder) / "test_cheap_lookups.exe"
            subprocess.run(["g++", "-std=c++17", "-Wall", "-Wextra", str(ROOT / "tools/test_cheap_lookups.cpp"), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == "__main__":
    unittest.main()
