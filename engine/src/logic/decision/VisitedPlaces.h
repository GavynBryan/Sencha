#pragma once

#include <core/containers/BoundedRing.h>
#include <gameplay_tags/GameplayTagId.h>
#include <math/Vec.h>

#include <vector>

// The places each group has reached lately, as a World resource the decision pass
// keeps and decision.visited_places reads. A group keeps its last 32.
class VisitedPlaces
{
public:
    void Advance(float elapsed) { Now += elapsed; }
    void Record(GameplayTagId group, const Vec3d& place);
    // Those of the last half minute, oldest first.
    [[nodiscard]] std::vector<Vec3d> Recent(GameplayTagId group) const;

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
    double Now = 0.0;
};
