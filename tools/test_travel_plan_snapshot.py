"""AiPlayerbot.TravelPlanSnapshot (think vs act, stage 2 step 1): a long move plan
(TravelNodeMap::getFullPath) may read a TravelPlanSnapshot taken once at its start
instead of the live bot.

The snapshot is exact only if:
- Take reads what the old code reads, in the same order and under the same conditions;
- every place that read the live bot reads the snapshot when the plan has one;
- the old path is untouched when it has none.

It is taken only for grounded player bots on maps 0 and 1. The switch is off by default,
read at its use site and documented. Mode 2 is a shadow compare (PLANSNAP) that never
changes the plan the bot gets."""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
PB = ROOT / "ai" / "playerbot"
CPP = (PB / "TravelNode.cpp").read_text(encoding="utf-8")
HDR = (PB / "TravelNode.h").read_text(encoding="utf-8")
CONFIG_H = (PB / "PlayerbotAIConfig.h").read_text(encoding="utf-8")
CONF = (ROOT / "conf" / "tortoise_bots.conf.dist").read_text(encoding="utf-8")
DOCS = (ROOT / "docs" / "server" / "settings" / "performance.md").read_text(encoding="utf-8")

KEY = "AiPlayerbot.TravelPlanSnapshot"


def strip_comments(text):
    return "\n".join(line.split("//", 1)[0].rstrip() for line in text.splitlines())


def body(text, start, end="\n}\n"):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


def squash(text):
    return re.sub(r"\s+", " ", text)


SRC = strip_comments(CPP)
TAKE = body(SRC, "TravelPlanSnapshot TravelPlanSnapshot::Take(Player* bot)")
CTX = body(SRC, "TravelCostContext::TravelCostContext(Unit* unit)")
AREA = body(SRC, "bool TravelCostContext::canUseAreaTrigger(uint32 triggerId)")
COST = body(SRC, "float TravelNodePath::getCost(TravelCostContext& context, uint32 cGold)")
SEARCH = body(SRC, "TravelNodeRoute TravelNodeMap::getRoute(TravelNode* start, TravelNode* goal, Unit* unit,")
ROUTE = body(SRC, "TravelNodeRoute TravelNodeMap::getRoute(WorldPosition startPos, WorldPosition endPos, std::vector<WorldPosition>& startPath,")
FULL = body(SRC, "TravelPath TravelNodeMap::getFullPath(WorldPosition startPos, WorldPosition endPos, Unit* unit)")
WANTED = body(SRC, "bool TravelPlanSnapshot::Wanted(Unit* unit)")

# The live start of the node search: from "else if (bot)" to the end of the teleport loop.
LIVE_START = SEARCH[SEARCH.index("else if (bot)\n    {\n        PlayerbotAI* ai = costContext.ai;"):SEARCH.index("if (open.size() == 0")]
SNAP_START = SEARCH[SEARCH.index("startStub->currentGold = snap->startGold;"):SEARCH.index("else if (bot)\n    {\n        PlayerbotAI* ai = costContext.ai;")]


class TakeMatchesOldReadsTest(unittest.TestCase):
    def test_cost_context_reads(self):
        for read in ("GetMapId()", "GetInstanceId()", "GetLevel()",
                     "PlayerbotAI::friendToAlliance(bot->GetFactionTemplateEntry())", "IsTaxiCheater()",
                     "GetSpeed(MOVE_RUN)", "GetSpeed(MOVE_SWIM)", "if (bot->HasSpell(1066))"):
            self.assertIn(read, CTX, read)
            self.assertIn(read, TAKE, read)

    def test_area_trigger_reads(self):
        for read in ("atEntry && at && atEntry->mapid ==", "at->requiredCondition && !sObjectMgr.IsConditionSatisfied(at->requiredCondition, bot, map, nullptr, (ConditionSource)CONDITION_FROM_AREATRIGGER_TELEPORT)",
                     "\"area trigger refused::\" + std::to_string(triggerId)", "at->destination.mapId == MAP_DEEPRUN_TRAM"):
            self.assertIn(read, AREA, read)
            self.assertIn(read, TAKE, read)

    def test_refusal_read_creates_no_value(self):
        # An uncreated refusal holds its default 0 (never > now): ask only where one exists.
        self.assertIn('ai->GetAiObjectContext()->HasValue("manual time", refused) &&', TAKE)
        self.assertIn("TimeManualSetValue(PlayerbotAI* ai, int32 defaultValue = 0",
                      (PB / "strategy" / "Value.h").read_text(encoding="utf-8"))

    def test_only_teleport_triggers_can_be_refused(self):
        lister = body(SRC, "static std::vector<uint32> const& TeleportAreaTriggers()")
        self.assertIn("if (sObjectMgr.GetAreaTriggerTeleport(i))", lister)
        action = (PB / "strategy" / "actions" / "AreaTriggerAction.cpp").read_text(encoding="utf-8")
        # AreaTriggerAction returns early for a trigger without a teleport, before any refusal.
        self.assertLess(action.index("if (!at)\n        return true;"), action.index("area trigger refused::"))

    def test_search_start_reads(self):
        for read in ("ai->HasCheat(BotCheatMask::gold)", 'AI_VALUE(std::list<ObjectGuid>, "group members")',
                     "if (!ai->IsGroupLeader() && player != bot)", "if (!ai->IsSafe(player))",
                     'PAI_VALUE2(uint32, "free money for", (uint32)NeedMoneyFor::travel)',
                     "bot->GetMoney()", 'AI_VALUE(WorldPosition, "home bind")', 'AI_VALUE(uint32, "death count")',
                     "std::vector<uint32> teleSpells = { 3561,3562,3563,3565,3566,3567,18960 };",
                     "if (bot->IsInCombat())", "if (!bot->HasSpell(spellId))", "if (!sServerFacade.IsSpellReady(bot, spellId))",
                     "if (!sSpellMgr.GetSpellTargetPosition(spellId))",
                     'AI_VALUE2(uint32, "has reagents for", spellId) == 0'):
            self.assertIn(read, LIVE_START, read)
            self.assertIn(read, TAKE, read)
        self.assertIn('AI_VALUE2(bool, "action useful", "hearthstone") && bot->IsAlive()', LIVE_START)
        self.assertIn('s.hearthUseful = AI_VALUE2(bool, "action useful", "hearthstone");', TAKE)
        self.assertIn("s.hearthUsable = s.hearthUseful && bot->IsAlive();", TAKE)

    def test_route_seed_and_speed(self):
        for read in ("GetGUIDLow()", "if (Group* group = bot->GetGroup())", "group->GetLeaderGuid().GetCounter()"):
            self.assertIn(read, SEARCH, read)
            self.assertIn(read, TAKE, read)
        self.assertIn("s.runSpeed = bot->GetSpeed(MOVE_RUN);", TAKE)
        self.assertIn("float unitSpeed = snap ? snap->runSpeed : unit ? unit->GetSpeed(MOVE_RUN) : 7.0f;", SEARCH)


class SnapshotReplacesLiveReadsTest(unittest.TestCase):
    def test_cost_context_reads_snapshot_first(self):
        self.assertLess(CTX.index("snap = TravelPlanSnapshot::For(unit);"), CTX.index("bot = dynamic_cast<Player*>(unit);"))
        self.assertIn("if (snap)\n        return !snap->areaTriggerRefused.count(triggerId);", AREA)

    def test_get_cost_has_no_live_bot_read_under_a_snapshot(self):
        self.assertIn("if (context.isPlayer)", COST)
        self.assertNotIn("Player* bot = context.bot;", COST)
        self.assertNotIn("bot->", COST.replace("context.bot->IsTaxiCheater()", ""))
        self.assertIn("bool const taxiCheater = context.snap ? context.taxiCheater : context.bot->IsTaxiCheater();", COST)
        for accessor in ("context.IsAlive()", "context.TaxiNodeKnown(taxiPath->to)", "context.IsAllianceTeam()",
                         "context.FactionTemplate()"):
            self.assertIn(accessor, COST, accessor)

    def test_search_snapshot_start_reads_no_bot(self):
        self.assertNotIn("bot->", SNAP_START)
        self.assertNotIn("AI_VALUE", SNAP_START)
        self.assertIn("startStub->currentGold = snap->startGold;", SNAP_START)
        self.assertIn("pushPortal(homeNode, 8690, std::max((uint32)2, (10 - snap->deathCount) * MINUTE));", SNAP_START)
        self.assertIn("pushPortal(homeNode, spellId, MINUTE);", SNAP_START)

    def test_search_rest_reads_no_bot_under_a_snapshot(self):
        rest = SEARCH[SEARCH.index("if (open.size() == 0"):]
        self.assertIn("!(snap ? snap->taxiCheater : bot->IsTaxiCheater())", rest)
        self.assertNotIn("bot->", rest.replace("!(snap ? snap->taxiCheater : bot->IsTaxiCheater())", ""))
        self.assertNotIn("if (bot", rest)

    def test_route_reads(self):
        self.assertIn("if (!snap && unit && unit->GetTransport())", ROUTE)
        self.assertEqual(ROUTE.count("snap ? snap->mapId =="), 3)  # getRoute x2, StartWalkReaches
        self.assertIn("hearthUseful = snap->hearthUseful;", ROUTE)

    def test_cost_accessors(self):
        for line in ("bool TravelCostContext::IsAlive() const { return snap ? snap->isAlive : bot->IsAlive(); }",
                     "bool TravelCostContext::IsAllianceTeam() const { return snap ? snap->isAllianceTeam : bot->GetTeam() == ALLIANCE; }",
                     "return node < snap->taxiNodeKnown.size() && snap->taxiNodeKnown[node];"):
            self.assertIn(line, SRC, line)


class SwitchTest(unittest.TestCase):
    def test_mode_zero_and_unqualified_bots_take_the_old_path(self):
        self.assertIn("if (mode == 0 || !TravelPlanSnapshot::Wanted(unit)) return getFullPathPlan(startPos, endPos, unit);",
                      squash(FULL))

    def test_snapshot_cost_is_profiled(self):
        self.assertIn('"route plan snapshot"', FULL)

    def test_only_grounded_bots_on_the_continents(self):
        self.assertIn("if (bot->GetMapId() != 0 && bot->GetMapId() != 1)", WANTED)
        self.assertIn("return !bot->GetTransport() && !bot->IsFlying() && !bot->IsTaxiFlying();", WANTED)

    def test_scope_is_per_thread_and_restores(self):
        self.assertIn("static thread_local TravelPlanSnapshot const* current = nullptr;", SRC)
        self.assertIn("CurrentPlanSnapshot() = previous;", SRC)
        self.assertIn("return current && unit && current->unit == unit ? current : nullptr;", SRC)

    def test_shadow_compares_only(self):
        shadow = FULL[FULL.index("if (mode == 2"):]
        self.assertIn("% kPlanSnapShadowEvery == 0", shadow)
        self.assertIn("constexpr uint32 kPlanSnapShadowEvery = 20;", SRC)
        self.assertEqual(shadow.count("getFullPathPlan(startPos, endPos, unit);"), 2)
        self.assertIn("LastRouteFail() = routeFail;", shadow)
        self.assertIn("oldSelfDiffer.fetch_add(1, std::memory_order_relaxed);", shadow)
        self.assertIn("PLANSNAP differ", shadow)
        self.assertIn("PLANSNAP summary", shadow)
        self.assertTrue(FULL.rstrip().endswith("return path;"))
        for plain in ("++plans", "++sampled", "++differ", "++oldSelfDiffer"):
            self.assertNotIn(plain, shadow)

    def test_read_at_use_site_default_off(self):
        reader = body(SRC, "static int TravelPlanSnapshotMode()")
        self.assertIn('FindConfigEntries("TravelPlanSnapshot")', reader)
        self.assertIn('sConfig.GetStringDefault("AiPlayerbot.TravelPlanSnapshot", "0")', reader)
        self.assertIn("read > 2 ? 2 : read", reader)
        self.assertNotIn("TravelPlanSnapshot", CONFIG_H)

    def test_movement_actions_snapshot_only_in_async_plan(self):
        # Move plan step 3 (AiPlayerbot.AsyncMovePlan) is the one MovementActions user: Take and Scope live in
        # AsyncMovePlanStep, nowhere else in the file (outside comments).
        moves = (PB / "strategy" / "actions" / "MovementActions.cpp").read_text(encoding="utf-8")
        body = moves.index("AsyncPlanStep AsyncMovePlanStep(")
        end = moves.index("\n    }\n", body)
        for i, line in enumerate(moves.splitlines()):
            if "TravelPlanSnapshot" not in line or line.lstrip().startswith("//"):
                continue
            offset = sum(len(l) + 1 for l in moves.splitlines()[:i])
            self.assertTrue(body < offset < end, "line %d: %s" % (i + 1, line.strip()))

    def test_documented(self):
        self.assertIn("# " + KEY + " = 0", CONF)
        self.assertIn("### `" + KEY + "`", DOCS)
        self.assertIn("oldSelfDiffer", DOCS)


if __name__ == "__main__":
    unittest.main()
