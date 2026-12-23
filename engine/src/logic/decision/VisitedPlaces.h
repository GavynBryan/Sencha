#pragma once

#include <core/containers/BoundedRing.h>
#include <gameplay_tags/GameplayTagId.h>
#include <math/Vec.h>
#include <spatial/candidates/CandidateTypes.h>

#include <span>
#include <vector>

// The places each group has reached lately. A group keeps its last 32.
class VisitedPlaces
{
public:
    void Record(GameplayTagId group, const Vec3d& place, double now);
    // Those of the last half minute; valid until the next call.
    [[nodiscard]] std::span<const CandidatePoint> Recent(GameplayTagId group, double now);
    void Clear() { Groups.clear(); }

private:
    struct Visit
    {
        Vec3d Place = Vec3d::Zero();
        double When = 0.0;
    };

    struct GroupVisits
    {
        GameplayTagId Group;
        BoundedRing<Visit> Visits;
    };

    std::vector<GroupVisits> Groups;
    std::vector<CandidatePoint> Points;
};
