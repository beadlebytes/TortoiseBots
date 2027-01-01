#pragma once

// What a vendor errand may sell, judged by the bot's item usage. One rule for the
// list (FindVendorItemsVisitor) and for the second look right before each item is
// sold (SellAction), so the two can't drift apart.

namespace ai
{
    // auctionCounts: stock kept for the auction house counts too. The list takes it
    // only now and then, on full bags. The second look always takes it: each sale
    // brings money and room, which turns "vendor" stock into "auction" stock, and
    // that is no reason to stop a sale.
    template <class Usage>
    constexpr bool IsVendorStock(Usage usage, bool hasSellPrice, bool auctionCounts)
    {
        if (usage == Usage::ITEM_USAGE_VENDOR)
            return true;

        if (auctionCounts && (usage == Usage::ITEM_USAGE_AH || usage == Usage::ITEM_USAGE_BROKEN_AH))
            return true;

        return usage == Usage::ITEM_USAGE_NONE && hasSellPrice;
    }

    // Why an errand sale sold nothing. stopped: items the second look kept.
    constexpr char const* SellErrandFailReason(unsigned stopped, unsigned sellable, unsigned vendorUsage)
    {
        if (stopped)
            return "stock is wanted after a new look";
        if (sellable)
            return "no vendor in reach";
        return vendorUsage ? "no vendor-usable stock" : "no vendor-usage stock";
    }
}
