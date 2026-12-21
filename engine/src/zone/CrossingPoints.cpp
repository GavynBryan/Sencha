#include <zone/CrossingPoints.h>

#include <algorithm>

const Vec3d* CrossingPoints::Find(EntityId root) const
{
    const auto found = std::ranges::lower_bound(Entries_, root, {}, &CrossingPoint::Root);
    return found != Entries_.end() && found->Root == root ? &found->Local : nullptr;
}
