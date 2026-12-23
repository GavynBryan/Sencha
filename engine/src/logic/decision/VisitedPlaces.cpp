#include "VisitedPlaces.h"

#include <algorithm>

namespace
{
    constexpr std::size_t kMaxVisits = 32;
    // A place visited this long ago is worth visiting again.
    constexpr double kRecentSeconds = 30.0;
}

void VisitedPlaces::Record(GameplayTagId group, const Vec3d& place, double now)
{
    if (!group.IsValid())
        return;
    auto found = std::ranges::find(Groups, group, &GroupVisits::Group);
    if (found == Groups.end())
        found = Groups.insert(Groups.end(), GroupVisits{ .Group = group, .Visits = BoundedRing<Visit>(kMaxVisits) });
    found->Visits.Push(Visit{ .Place = place, .When = now });
}

std::span<const CandidatePoint> VisitedPlaces::Recent(GameplayTagId group, double now)
{
    Points.clear();
    const auto found = std::ranges::find(Groups, group, &GroupVisits::Group);
    if (group.IsValid() && found != Groups.end())
        found->Visits.ForEach([&](const Visit& visit) {
            if (now - visit.When < kRecentSeconds)
                Points.push_back(CandidatePoint{ .Position = visit.Place });
        });
    return Points;
}
