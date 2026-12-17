"""AiPlayerbot.RpgRelevanceCache: the rpg target pick may build its rpg trigger
list once per pick (BuildRpgRelevanceNodes) instead of once per candidate
(getMaxRelevance). The cache is exact only if:
- the list is built the same way as getMaxRelevance (same strategy filter, same
  trigger lookups and handler reads);
- the per-target pass keeps the same skips, order, reason rules and result scale;
- no trigger has handlers that depend on state (Trigger::getHandlers is never
  overridden).
The switch is off by default, read at its use site and documented. Mode 2 is a
shadow compare (RPGCACHE) that never changes the pick."""
import pathlib
import re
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
    def test_same_skips_in_same_order(self):
        self.assertIn("< maxRelevance", OLD)
        self.assertIn("if (node.relevance < maxRelevance)", CACHED)
        self.assertLess(CACHED.index("node.relevance < maxRelevance"), CACHED.index("node.trigger->IsActive()"))
        self.assertIn("if (!trigger->IsActive())", OLD)
        self.assertIn("for (RpgRelevanceNode const& node : nodes)", CACHED)

    def test_same_reason_rules(self):
        self.assertIn("rgpActionReason[guidP] = subAction->GetRpgActionName();", OLD)
        self.assertIn("if (node.lastSubAction) rgpActionReason[guidP] = node.lastSubAction->GetRpgActionName();",
                      squash(CACHED))
        # The name is asked after the candidate is the rpg target (the craft sub action reads it).
        self.assertLess(CACHED.index('SET_AI_VALUE(GuidPosition, "rpg target", guidP);'),
                        CACHED.index("GetRpgActionName()"))
        self.assertIn("if (node.isRpg) { maxRelevance = node.relevance; if (rgpActionReason[guidP].empty()) "
                      "rgpActionReason[guidP] = node.triggerName; }", squash(CACHED))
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
        # Each node's work for a target is timed after the relevance skip, around IsActive and the reason.
        start = CACHED.index("NodeProfile const profile(node.profSlot);")
        self.assertLess(CACHED.index("if (node.relevance < maxRelevance)"), start)
        self.assertLess(start, CACHED.index("node.trigger->IsActive()"))
        self.assertIn("~NodeProfile() { if (entered) ai::turnprof::Leave(); }", CACHED)
        self.assertIn("slot && ai::turnprof::Active() && ai::turnprof::Enter(slot)", CACHED)
        self.assertIn("rpg eval <trigger>", DOCS)

    def test_shadow_compares_only_and_has_a_control(self):
        shadow = TARGETS[TARGETS.index("relevanceCacheMode == 2"):]
        self.assertIn("% kRpgCacheShadowEvery == 0", shadow)
        self.assertIn("constexpr uint32 kRpgCacheShadowEvery = 20;", SRC)
        self.assertEqual(shadow.count("runOld("), 2)
        self.assertIn("rpgOldSelfDiffer.fetch_add(1, std::memory_order_relaxed);", shadow)
        self.assertIn("RPGCACHE differ", shadow)
        self.assertIn("RPGCACHE summary", shadow)
        # The cached reason is put back, and relevance is never overwritten by the old run.
        self.assertIn("rgpActionReason[guidP] = cachedReason;", shadow)
        self.assertNotIn("relevance = oldRelevance", shadow)
        for plain in ("++rpgChecks", "++rpgSampled", "++rpgDiffer", "++rpgOldSelfDiffer"):
            self.assertNotIn(plain, shadow)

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


if __name__ == "__main__":
    unittest.main()
