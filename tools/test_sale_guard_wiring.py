"""The second look before each item of a vendor errand (SellAction::StillVendorStock)."""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
SELL = (ROOT / "ai/playerbot/strategy/actions/SellAction.cpp").read_text(encoding="utf-8")
VISITORS = (ROOT / "ai/playerbot/strategy/ItemVisitors.h").read_text(encoding="utf-8")
USAGE = (ROOT / "ai/playerbot/strategy/values/ItemUsageValue.h").read_text(encoding="utf-8")
POLICY_TEST = (ROOT / "tools/test_vendor_stock_policy.cpp").read_text(encoding="utf-8")


def body(source, start):
    begin = source.index(start)
    return source[begin:source.index("\n}\n", begin)]


class SaleGuardWiringTest(unittest.TestCase):
    def test_looks_right_before_the_sale_and_only_on_an_errand(self):
        execute = body(SELL, "bool SellAction::Execute(Event& event)")
        self.assertIn('bool const errandSale = event.GetSource() == "rpg action" && text == "vendor";', execute)
        look = execute.index("if (errandSale && !StillVendorStock(*i, stopped))")
        self.assertLess(execute.index("AltBotMayVendorItem("), look)
        self.assertLess(look, execute.index("if (Sell(requester, *i, vendor))"))
        self.assertEqual(SELL.count("StillVendorStock("), 2)

    def test_the_second_look_is_a_plain_read(self):
        look = body(SELL, "bool SellAction::StillVendorStock(Item* item, std::vector<StoppedStock>& stopped)")
        self.assertIn('ItemUsage const now = AI_VALUE2(ItemUsage, "item usage", qualifier);', look)
        self.assertLess(look.index("AI_VALUE2_LAZY("), look.index("AI_VALUE2("))
        self.assertIn("IsVendorStock(now, item->GetProto()->SellPrice != 0, true)", look)

    def test_one_row_for_all_stacks_of_an_item(self):
        look = body(SELL, "bool SellAction::StillVendorStock(")
        self.assertNotIn("logEvent(", look)
        self.assertLess(look.index("stock.stacks++;"), look.index("stopped.push_back({qualifier, item->GetProto(), before, now, 1});"))
        execute = body(SELL, "bool SellAction::Execute(Event& event)")
        self.assertEqual(SELL.count('"SellStopped"'), 1)
        self.assertLess(execute.index("for (StoppedStock const& stock : stopped)"), execute.index('"SellStopped"'))
        self.assertIn("std::to_string(stock.stacks)", execute)

    def test_the_list_uses_the_same_rule(self):
        visitor = VISITORS[VISITORS.index("class FindVendorItemsVisitor"):]
        self.assertIn("return IsVendorStock(usage, item->GetProto()->SellPrice != 0, includeAH);", visitor)
        self.assertNotIn("ITEM_USAGE_", visitor)

    def test_a_stop_clears_the_need_and_is_named(self):
        execute = body(SELL, "bool SellAction::Execute(Event& event)")
        self.assertIn("SellErrandFailReason(stoppedStacks, refusedItems, sellable, vendorUsage)", execute)
        cleared = execute[execute.index("if (soldItems || stoppedStacks)"):]
        for need in ("can sell", "should sell", "vendor trip needed"):
            self.assertIn('RESET_AI_VALUE(bool, "%s");' % need, cleared)
        self.assertNotIn("vendor trip since", cleared)

    def test_policy_test_has_the_real_numbers(self):
        pairs = re.findall(r"(ITEM_USAGE_\w+) = (\d+)", POLICY_TEST)
        self.assertEqual(len(pairs), 4)
        for name, number in pairs:
            self.assertRegex(USAGE, r"\b%s = %s\b" % (name, number))


if __name__ == "__main__":
    unittest.main()
