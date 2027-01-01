#pragma once

// What a vendor errand may sell, judged by the bot's item usage. One rule for the
// list (FindVendorItemsVisitor) and for the second look right before each item is
// sold (SellAction), so the two can't drift apart.

namespace ai
{
    // auctionCounts: stock kept for the auction house counts too. The list takes it
    // only now and then, on full bags. The second look always takes it: each sale
    // brings money and room, which turns "vendor" stock into "auction" stock, and
    // that is no reason to stop a sale. Stock that money or room makes worth keeping
    // (to disenchant, to craft with) does stop.
    template <class Usage>
    constexpr bool IsVendorStock(Usage usage, bool hasSellPrice, bool auctionCounts)
    {
        if (usage == Usage::ITEM_USAGE_VENDOR)
            return true;

        if (auctionCounts && (usage == Usage::ITEM_USAGE_AH || usage == Usage::ITEM_USAGE_BROKEN_AH))
            return true;

        return usage == Usage::ITEM_USAGE_NONE && hasSellPrice;
    }

    // Why an errand sale sold nothing. stopped: stacks the second look kept. refused: items
    // offered to the vendor that did not go: there was a vendor, and the second look is not the reason.
    constexpr char const* SellErrandFailReason(unsigned stopped, unsigned refused, unsigned sellable, unsigned vendorUsage)
    {
        if (refused)
            return "stock was refused at the vendor";
        if (stopped)
            return "stock is wanted after a new look";
        if (sellable)
            return "no vendor in reach";
        return vendorUsage ? "no vendor-usable stock" : "no vendor-usage stock";
    }
}
