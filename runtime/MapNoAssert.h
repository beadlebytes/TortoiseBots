#pragma once

// WorldObject::GetMap() asserts on an object that is in no map (a player in a
// far teleport, at a loading screen, logging in or out), and a failed assert
// ends the server. 2026-12-17 21:59: `.bot run ... stop` released a binding
// while one of its bots was between maps, Commander's OnInstanceMap asked
// `bot->GetMap() && ...`, and mangosd went down (info.log: "Assertion in
// WorldObject::GetMap failed: m_currMap"; the fault shows in libmysql.dll only
// because its SIGABRT handler breaks).
//
// So: a null check reads FindMap() (the same pointer, no assert), and two
// objects' maps are compared with SameMapNoAssert. GetMap() is for code that
// has already established the object is in the world.

// Both objects are in a map, and it is the same map (the same instance copy).
template <class A, class B>
inline bool SameMapNoAssert(const A* a, const B* b)
{
    if (!a || !b)
        return false;
    auto* const mapA = a->FindMap();
    return mapA && mapA == b->FindMap();
}
