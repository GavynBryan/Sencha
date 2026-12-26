#pragma once

#include <math/geometry/2d/Rect2d.h>

#include <span>
#include <vector>

// The way an arrow takes, as the points of a line.

// Out to the right of `from`, and into the left side of `to` at its title.
[[nodiscard]] std::vector<Vec2d> RouteToBox(Vec2d from, const Rect2d& to);
// Out to the right of `from`, and to the left of `to`.
[[nodiscard]] std::vector<Vec2d> RouteToPoint(Vec2d from, Vec2d to);
// Straight, from edge to edge, `aside` to the right of the line between the middles, which must be apart.
[[nodiscard]] std::vector<Vec2d> RouteBetweenBoxes(const Rect2d& from, const Rect2d& to, float aside);
// Straight out of `from` to `level`, along it, and straight into `to`, `aside` to the right of their middles.
[[nodiscard]] std::vector<Vec2d> RouteAtLevel(const Rect2d& from, const Rect2d& to, float level, float aside);
// How far aside, either way, such an arrow still starts and ends inside both.
[[nodiscard]] float RoomBetweenBoxes(const Rect2d& from, const Rect2d& to);
// Out of the top of a box and back in, `aside` further left and higher than the first.
[[nodiscard]] std::vector<Vec2d> RouteBackToBox(const Rect2d& box, float aside);
[[nodiscard]] float RoomOnTopOfBox(const Rect2d& box);
// Out to the right of `from`, over the top of the box it is on, and into its left side at its title.
[[nodiscard]] std::vector<Vec2d> RouteAroundBox(Vec2d from, const Rect2d& box, float aside);

[[nodiscard]] float RouteLength(std::span<const Vec2d> route);
// The point a `fraction` of the way along.
[[nodiscard]] Vec2d PointAlongRoute(std::span<const Vec2d> route, float fraction);

// To the nearest point of it.
[[nodiscard]] float DistanceToRoute(std::span<const Vec2d> route, Vec2d point);

[[nodiscard]] bool OverlapsAny(std::span<const Rect2d> others, const Rect2d& at);
