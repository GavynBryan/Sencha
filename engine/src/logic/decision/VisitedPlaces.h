#pragma once

#include <gameplay_tags/GameplayTagId.h>
#include <math/Vec.h>
#include <spatial/candidates/CandidateTypes.h>

#include <cstddef>
#include <span>
#include <vector>

// The places each group has reached lately. A group keeps its last 32.
class VisitedPlaces
{
public:
    void Record(GameplayTagId group, const Vec3d& place, double now);
    // Those of the last half minute; valid until the next call.
    [[nodiscard]] std::span<const CandidatePoint> Recent(GameplayTagId group, double now);

private:
    struct Visit
    {
        Vec3d Place = Vec3d::Zero();
        double When = 0.0;
    };

    struct GroupVisits
    {
        GameplayTagId Group;
        std::vector<Visit> Visits;
        // The oldest once full, which the next visit overwrites.
        std::size_t Next = 0;
    };

    std::vector<GroupVisits> Groups;
    std::vector<CandidatePoint> Points;
};
