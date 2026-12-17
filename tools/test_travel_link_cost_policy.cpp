#include "../ai/playerbot/TravelLinkCostPolicy.h"

#include <cstdlib>
#include <iostream>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using ai::TravelLinkFloorDistance;

int main()
{
    std::cout << "Starting TortoiseBots travel link cost policy tests...\n";

    // Node 1303 -> 2035: stored 0.1, nodes 300 yd apart: priced at 300.
    CHECK(TravelLinkFloorDistance(true, true, 0.1f, 300.0f) == 300.0f);
    // A real walk link (path longer than the straight line) is kept.
    CHECK(TravelLinkFloorDistance(true, true, 1059.7f, 900.0f) == 1059.7f);
    // A stored distance at half the straight line or more is kept.
    CHECK(TravelLinkFloorDistance(true, true, 60.0f, 100.0f) == 60.0f);
    CHECK(TravelLinkFloorDistance(true, true, 49.0f, 100.0f) == 100.0f);
    // Nodes within 30 yd: a near-free link between neighbours is fine.
    CHECK(TravelLinkFloorDistance(true, true, 0.1f, 25.0f) == 0.1f);
    // Not a walk link (portals, transports, flights, area triggers): unchanged.
    CHECK(TravelLinkFloorDistance(false, true, 0.1f, 300.0f) == 0.1f);
    // Nodes on different maps: unchanged.
    CHECK(TravelLinkFloorDistance(true, false, 0.1f, 300.0f) == 0.1f);

    std::cout << "All travel link cost policy tests passed.\n";
    return 0;
}
