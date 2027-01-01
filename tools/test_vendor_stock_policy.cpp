#include "../ai/playerbot/policy/gear/VendorStockPolicy.h"

#include <cstdlib>
#include <iostream>
#include <string>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

// The names and numbers of ai::ItemUsage (ItemUsageValue.h; the wiring test compares them).
enum class Usage
{
    ITEM_USAGE_NONE = 0,
    ITEM_USAGE_AH = 9,
    ITEM_USAGE_BROKEN_AH = 10,
    ITEM_USAGE_VENDOR = 12
};

// The rule as it stood in FindVendorItemsVisitor before it was shared.
static bool OldRule(Usage usage, bool hasSellPrice, bool includeAH)
{
    if (usage == Usage::ITEM_USAGE_VENDOR)
        return true;
    if (includeAH && (usage == Usage::ITEM_USAGE_AH || usage == Usage::ITEM_USAGE_BROKEN_AH))
        return true;
    if (usage == Usage::ITEM_USAGE_NONE && hasSellPrice)
        return true;
    return false;
}

int main()
{
    using ai::IsVendorStock;
    using ai::SellErrandFailReason;

    // The list: the old rule for every usage.
    for (int usage = 0; usage <= 15; ++usage)
        for (bool price : { false, true })
            for (bool auction : { false, true })
                CHECK(IsVendorStock(Usage(usage), price, auction) == OldRule(Usage(usage), price, auction));

    // The second look never stops what either list takes, unless the usage changed.
    for (int usage = 0; usage <= 15; ++usage)
        for (bool price : { false, true })
            CHECK(!IsVendorStock(Usage(usage), price, false) || IsVendorStock(Usage(usage), price, true));

    // Vendor stock that turned into auction stock during the sale still goes.
    CHECK(IsVendorStock(Usage::ITEM_USAGE_AH, true, true));
    CHECK(IsVendorStock(Usage::ITEM_USAGE_BROKEN_AH, true, true));

    // Anything the bot wants stays: equip, quest, skill, use, guild task, disenchant, keep, ammo, forced.
    for (int usage : { 1, 2, 3, 4, 5, 6, 7, 8, 11, 13, 14, 15 })
        CHECK(!IsVendorStock(Usage(usage), true, true));

    // Why nothing was sold: a stop is named only if nothing else was offered, the rest as before.
    CHECK(SellErrandFailReason(2, 0, 3, 1) == std::string("stock is wanted after a new look"));
    CHECK(SellErrandFailReason(0, 0, 3, 0) == std::string("no vendor in reach"));
    CHECK(SellErrandFailReason(0, 0, 0, 1) == std::string("no vendor-usable stock"));
    CHECK(SellErrandFailReason(0, 0, 0, 0) == std::string("no vendor-usage stock"));

    // Others were offered and did not go: not the second look's doing.
    CHECK(SellErrandFailReason(2, 1, 3, 1) == std::string("stock was refused at the vendor"));
    CHECK(SellErrandFailReason(0, 1, 3, 0) == std::string("stock was refused at the vendor"));

    std::cout << "vendor stock policy OK\n";
    return 0;
}
