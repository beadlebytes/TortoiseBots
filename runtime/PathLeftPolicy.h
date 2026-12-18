#pragma once

// The way left on the lead bot's own walk path (planner R7a, 2026-12-18): the run's stuck test measured the straight
// distance to the step's point, and at Deadmines lab_tunnel the mesh way is 60-73 yd round a wall against 32 yd
// straight; the straight distance grows on the first leg, so a lead walking fine looked stuck. The glue reads the
// lead bot's "last movement" path (the mesh points it follows) and this header measures the way left along it.
//
// Pure: no core includes. Test: tools/test_path_left_policy.cpp.

#include <cmath>
#include <cstddef>
#include <vector>

namespace TortoiseBots
{
namespace PathLeft
{

// The path must end this close to the walk's point to be the walk's path (a path of an older move ends elsewhere).
constexpr float kPathEndYd = 10.0f;
// The lead bot must stand this close to the path to be on it (a path it left behind is not its way).
constexpr float kOffPathYd = 8.0f;
// A drop of the way left by this much is progress (the run's still clock starts over).
constexpr float kProgressYd = 3.0f;

struct Pt
{
    float x = 0.0f, y = 0.0f, z = 0.0f;
};

inline float Dist(const Pt& a, const Pt& b)
{
    float const dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// The way left from `lead` to `target` along `path`: from the lead bot to its nearest spot on the path, on along the
// path to its end, then straight to the target. False (no measure) for a path of fewer than 2 points, a path that
// ends more than kPathEndYd from the target, or a lead bot more than kOffPathYd off the path.
inline bool Remaining(const std::vector<Pt>& path, const Pt& lead, const Pt& target, float& outYd)
{
    if (path.size() < 2 || Dist(path.back(), target) > kPathEndYd)
        return false;
    std::size_t bestSeg = 0;
    float bestOff = -1.0f, bestT = 0.0f;
    for (std::size_t i = 0; i + 1 < path.size(); ++i)
    {
        Pt const& a = path[i];
        Pt const& b = path[i + 1];
        float const dx = b.x - a.x, dy = b.y - a.y, dz = b.z - a.z;
        float const len2 = dx * dx + dy * dy + dz * dz;
        float t = len2 > 0.0f ? ((lead.x - a.x) * dx + (lead.y - a.y) * dy + (lead.z - a.z) * dz) / len2 : 0.0f;
        t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
        Pt const on{a.x + dx * t, a.y + dy * t, a.z + dz * t};
        float const off = Dist(lead, on);
        // Ties go to the later segment: a path that doubles back is measured from where the lead bot got to.
        if (bestOff < 0.0f || off <= bestOff)
        {
            bestOff = off;
            bestSeg = i;
            bestT = t;
        }
    }
    if (bestOff > kOffPathYd)
        return false;
    Pt const& a = path[bestSeg];
    Pt const& b = path[bestSeg + 1];
    float way = bestOff + Dist(a, b) * (1.0f - bestT);
    for (std::size_t i = bestSeg + 1; i + 1 < path.size(); ++i)
        way += Dist(path[i], path[i + 1]);
    outYd = way + Dist(path.back(), target);
    return true;
}

} // namespace PathLeft
} // namespace TortoiseBots
