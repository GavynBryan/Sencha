#pragma once

#include <ecs/EntityId.h>
#include <math/Vec.h>

#include <span>
#include <vector>

struct CrossingPoint
{
    EntityId Root{};
    // In the root's own space, unscaled.
    Vec3d Local = Vec3d::Zero();
};

// A World resource: the point by which each root near an aperture crosses it, for those that do not
// cross by their origin. A body crosses by its centre of mass, so which side of a plane it is drawn
// on is asked of that point. Written after each step; not saved.
class CrossingPoints
{
public:
    // `points` in entity order.
    void Replace(std::span<const CrossingPoint> points) { Entries_.assign(points.begin(), points.end()); }
    // Null for a root that crosses by its origin.
    [[nodiscard]] const Vec3d* Find(EntityId root) const;
    [[nodiscard]] std::span<const CrossingPoint> Entries() const { return Entries_; }

private:
    std::vector<CrossingPoint> Entries_;
};
