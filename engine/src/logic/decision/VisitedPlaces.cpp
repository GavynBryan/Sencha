#include "VisitedPlaces.h"

#include <algorithm>

namespace
{
    constexpr std::size_t kMaxVisits = 32;
    // A place visited this long ago is worth visiting again.
    constexpr double kRecentSeconds = 30.0;
}

void VisitedPlaces::Record(GameplayTagId group, const Vec3d& place)
{
    if (!group.IsValid())
        return;
    auto found = std::ranges::find(Groups, group, &GroupVisits::Group);
    if (found == Groups.end())
        found = Groups.insert(Groups.end(), GroupVisits{ .Group = group, .Visits = BoundedRing<Visit>(kMaxVisits) });
    found->Visits.Push(Visit{ .Place = place, .When = Now });
}

std::vector<Vec3d> VisitedPlaces::Recent(GameplayTagId group) const
{
    std::vector<Vec3d> places;
    const auto found = std::ranges::find(Groups, group, &GroupVisits::Group);
    if (group.IsValid() && found != Groups.end())
        found->Visits.ForEach([&](const Visit& visit) {
            if (Now - visit.When < kRecentSeconds)
                places.push_back(visit.Place);
        });
    return places;
}
