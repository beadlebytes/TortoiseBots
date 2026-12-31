"""Travel leg chaining: the next leg dispatches in the same turn when the
current leg's spline is nearly finished.

Pins the wiring, not the math (the policy itself is tested in
tools/test_travel_leg_chain_policy.cpp):
- DispatchMovement wakes the next turn a margin BEFORE a spline leg ends
  (TRAVEL_LEG_CHAIN_REMAIN_MS), instead of after the leg time capped at
  MaxWaitForMove.
- The travel action stays useful at the spline tail (TravelLegChainDue) so
  Execute dispatches the next leg in the same turn; pure walk legs only,
  and a failed move (or a path with fewer than 2 points) never chains.
"""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
TRAVEL = (ROOT / "ai/playerbot/strategy/actions/MoveToTravelTargetAction.cpp").read_text()
MOVEMENT = (ROOT / "ai/playerbot/strategy/actions/MovementActions.cpp").read_text()
HEADER = (ROOT / "ai/playerbot/strategy/actions/MoveToTravelTargetAction.h").read_text()


class LegChainDispatchWiringTest(unittest.TestCase):
    def test_spline_leg_wakes_before_it_ends(self):
        fn = MOVEMENT[MOVEMENT.index("bool MovementAction::DispatchMovement("):]
        fn = fn[:fn.index("Unit* MovementAction::GetMover(")]
        self.assertIn("float const chainMarginDist = static_cast<float>(TRAVEL_LEG_CHAIN_REMAIN_MS) / 1000.0f * bot->GetSpeed(MOVE_RUN);", fn)
        self.assertIn("float const chainWait = size > chainMarginDist ? size - chainMarginDist : 0.0f;", fn)
        self.assertIn("WaitForLeg(chainWait);", fn)

    def test_leg_wait_is_the_move_wait_unless_sleep_is_allowed(self):
        fn = MOVEMENT[MOVEMENT.index("void MovementAction::WaitForLeg(float distance)"):]
        fn = fn[:fn.index("\n}\n")]
        # Alone, out of combat and nobody waiting for it; the sleep is the leg's own time.
        self.assertIn("bool const sleepAllowed = sPlayerbotAIConfig.poolTravelLegSleep && ai->PoolSleepAllowed() &&\n"
                      "        !bot->IsInCombat() && ai->GetState() == BotState::BOT_STATE_NON_COMBAT &&\n"
                      "        !bot->InBattleGround() && !bot->GetGroup() && !IsReaction();", fn)
        self.assertIn("float legMs = 1000.0f * MoveDelay(distance) + sPlayerbotAIConfig.reactDelay;", fn)
        self.assertIn("if (!sleepAllowed)\n    {\n        WaitForReach(distance);\n        return;\n    }", fn)


class LegChainTravelWiringTest(unittest.TestCase):
    def test_tail_check_runs_before_the_moving_gate(self):
        fn = TRAVEL[TRAVEL.index("bool MoveToTravelTargetAction::isUseful()"):]
        tail = fn.index("TravelLegChainDue(ai, bot)")
        self.assertLess(tail, fn.index("LastChangeDelay() < 10"))

    def test_chains_only_while_moving(self):
        fn = TRAVEL[TRAVEL.index("bool MoveToTravelTargetAction::isUseful()"):]
        self.assertIn("bot->IsMoving() && TravelLegChainDue(ai, bot)", fn)

    def test_pure_walk_only(self):
        helper = TRAVEL[TRAVEL.index("bool MoveToTravelTargetAction::TravelLegChainDue("):]
        helper = helper[:helper.index("ai::TravelStand::Move MoveToTravelTargetAction::CheckTravelStand(")]
        for guard in ("IsInCombat()", "IsTaxiFlying()", "IsFlying()", "IsMounted()",
                      "IsBeingTeleported()", "GetTransport()", "InBattleGround()",
                      "IsInWater()", "IsUnderwater()", "MOVEFLAG_SWIMMING",
                      "IsDungeon()", "BOT_STATE_COMBAT"):
            self.assertIn(guard, helper)

    def test_failure_handling_untouched(self):
        helper = TRAVEL[TRAVEL.index("bool MoveToTravelTargetAction::TravelLegChainDue("):]
        helper = helper[:helper.index("ai::TravelStand::Move MoveToTravelTargetAction::CheckTravelStand(")]
        self.assertIn("moveFailReason != MOVE_FAIL_NONE", helper)
        self.assertIn("GetPath().size() < 2", helper)
        self.assertIn("IsWalkable()", helper)

    def test_own_spline_only(self):
        helper = TRAVEL[TRAVEL.index("bool MoveToTravelTargetAction::TravelLegChainDue("):]
        helper = helper[:helper.index("ai::TravelStand::Move MoveToTravelTargetAction::CheckTravelStand(")]
        self.assertIn('"DispatchMovement"', helper)
        self.assertIn("TravelLegChainDecide", helper)
    def test_helper_declared(self):
        self.assertIn("bool TravelLegChainDue(PlayerbotAI* ai, Player* bot);", HEADER)


if __name__ == "__main__":
    unittest.main()
