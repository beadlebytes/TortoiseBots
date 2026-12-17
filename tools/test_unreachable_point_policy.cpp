#include "../ai/playerbot/UnreachablePointPolicy.h"

#include <cstdlib>
#include <iostream>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using ai::DeathAvoidSpot;
using ai::IsDeathPositionAvoided;
using ai::kUnreachableNotedMs;
using ai::kUnreachableRefusedMs;
using ai::kUnreachablePointSlots;
using ai::NoteUnreachablePoint;
using ai::PurposeRemembersUnreachablePoints;
using ai::PathEndsOffNavIsland;
using ai::ShouldNoteUnreachablePoint;
using ai::NavIslandFromStart;

int main()
{
    std::cout << "Starting TortoiseBots unreachable point policy tests...\n";

    // Only the many-point purposes take it: fishing and generic rpg.
    CHECK(PurposeRemembersUnreachablePoints(true, false));
    CHECK(PurposeRemembersUnreachablePoints(false, true));
    CHECK(!PurposeRemembersUnreachablePoints(false, false));
    // Quest objectives and grind spots take it too; quest givers do not.
    CHECK(PurposeRemembersUnreachablePoints(false, false, true));
    CHECK(!PurposeRemembersUnreachablePoints(false, false, false));

    // The island signature on the raw core path.
    // Hatecrest: the last point within 10 yd in the plane but 29 yd above the target.
    CHECK(PathEndsOffNavIsland(true, 0.0f, 29.0f));
    CHECK(PathEndsOffNavIsland(true, 8.0f, 29.0f));
    // Far off in the plane on the walkable mesh.
    CHECK(PathEndsOffNavIsland(true, 55.0f, 0.0f));
    // A land cliff target reached: the path ends on it.
    CHECK(!PathEndsOffNavIsland(true, 1.5f, 0.4f));
    // A target in mid-water over a floor poly: the last point below it.
    CHECK(!PathEndsOffNavIsland(true, 2.0f, -12.0f));
    // Only a NORMAL answer: INCOMPLETE and NOPATH are judged elsewhere.
    CHECK(!PathEndsOffNavIsland(false, 0.0f, 29.0f));
    CHECK(!PathEndsOffNavIsland(false, 55.0f, 0.0f));
    // At the limits: 10 yd in the plane and 5 yd above are still on the mesh.
    CHECK(!PathEndsOffNavIsland(true, 10.0f, 5.0f));

    // From A (the walk test): NORMAL as before; INCOMPLETE only near B in the plane.
    CHECK(NavIslandFromStart(true, false, 0.0f, 29.0f));
    CHECK(NavIslandFromStart(false, true, 0.0f, 29.0f));   // Hatecrest from A: the roof over B
    CHECK(NavIslandFromStart(false, true, 25.0f, 0.0f));   // an unlinked island 25 yd off
    CHECK(!NavIslandFromStart(false, true, 200.0f, 0.0f)); // a long pair cut short 200 yd off B
    CHECK(!NavIslandFromStart(false, true, 2.0f, -12.0f)); // mid-water B over the floor
    CHECK(!NavIslandFromStart(false, false, 0.0f, 29.0f)); // neither NORMAL nor INCOMPLETE

    // What a failed trip notes: NOPATH for fishing and generic rpg only;
    // the island signature for those and for quest objectives and grind.
    CHECK(ShouldNoteUnreachablePoint(true, false, true, false));
    CHECK(!ShouldNoteUnreachablePoint(true, false, false, true));
    CHECK(!ShouldNoteUnreachablePoint(true, true, false, true));
    CHECK(ShouldNoteUnreachablePoint(false, true, false, true));
    CHECK(ShouldNoteUnreachablePoint(false, true, true, false));
    CHECK(!ShouldNoteUnreachablePoint(false, true, false, false));
    CHECK(!ShouldNoteUnreachablePoint(false, false, true, true));

    std::uint32_t const NOW = 1'000'000;
    std::uint32_t const MAP = 0;

    {
        // One failure only notes the point; the second refuses it and the
        // points around it, while a point 40 yd away stays open.
        DeathAvoidSpot noted[kUnreachablePointSlots] = {};
        DeathAvoidSpot refused[kUnreachablePointSlots] = {};
        CHECK(!NoteUnreachablePoint(noted, refused, MAP, -5189.0f, 36.0f, NOW));
        CHECK(!IsDeathPositionAvoided(MAP, -5189.0f, 36.0f, NOW, refused, kUnreachablePointSlots));
        CHECK(NoteUnreachablePoint(noted, refused, MAP, -5185.0f, 40.0f, NOW + 1000));
        CHECK(IsDeathPositionAvoided(MAP, -5189.0f, 36.0f, NOW + 2000, refused, kUnreachablePointSlots));
        CHECK(IsDeathPositionAvoided(MAP, -5180.0f, 30.0f, NOW + 2000, refused, kUnreachablePointSlots));
        CHECK(!IsDeathPositionAvoided(MAP, -5149.0f, 36.0f, NOW + 2000, refused, kUnreachablePointSlots));
        CHECK(!IsDeathPositionAvoided(MAP + 1, -5189.0f, 36.0f, NOW + 2000, refused, kUnreachablePointSlots));
    }

    {
        // A failure noted long ago does not pair with a new one.
        DeathAvoidSpot noted[kUnreachablePointSlots] = {};
        DeathAvoidSpot refused[kUnreachablePointSlots] = {};
        CHECK(!NoteUnreachablePoint(noted, refused, MAP, -5189.0f, 36.0f, NOW));
        CHECK(!NoteUnreachablePoint(noted, refused, MAP, -5189.0f, 36.0f, NOW + kUnreachableNotedMs + 1000));
        CHECK(!IsDeathPositionAvoided(MAP, -5189.0f, 36.0f, NOW + kUnreachableNotedMs + 2000, refused, kUnreachablePointSlots));
    }

    {
        // The refusal lapses after its window, and a refused point stays
        // refused when noted again.
        DeathAvoidSpot noted[kUnreachablePointSlots] = {};
        DeathAvoidSpot refused[kUnreachablePointSlots] = {};
        NoteUnreachablePoint(noted, refused, MAP, -5189.0f, 36.0f, NOW);
        CHECK(NoteUnreachablePoint(noted, refused, MAP, -5189.0f, 36.0f, NOW + 1000));
        CHECK(NoteUnreachablePoint(noted, refused, MAP, -5189.0f, 36.0f, NOW + 5000));
        CHECK(IsDeathPositionAvoided(MAP, -5189.0f, 36.0f, NOW + kUnreachableRefusedMs - 1000, refused, kUnreachablePointSlots));
        CHECK(!IsDeathPositionAvoided(MAP, -5189.0f, 36.0f, NOW + kUnreachableRefusedMs + 10000, refused, kUnreachablePointSlots));
    }

    std::cout << "All unreachable point policy tests passed.\n";
    return 0;
}
