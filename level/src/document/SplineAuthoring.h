#pragma once

#include <ecs/EntityId.h>
#include <math/geometry/3d/CubicSpline.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

class EditorScene;
class World;
class WorldDocument;
struct ContentRiskRecord;

// A spline as an edit leaves it: every function here gives a changed one, in the spline's own frame.
struct SplineForm
{
    std::vector<SplineKnot> Knots;
    bool Closed = false;

    bool operator==(const SplineForm&) const = default;
};

// None for an entity without a spline.
[[nodiscard]] std::optional<SplineForm> SplineFormOf(const World& world, EntityId entity);
void WriteSplineForm(EditorScene& scene, EntityId entity, const SplineForm& spline);
[[nodiscard]] bool IsWithinReach(const SplineForm& spline);

// From one point to the next; a closed spline has one more, back to the first.
[[nodiscard]] std::size_t SplineStretchCount(const SplineForm& spline);
[[nodiscard]] CubicBezier SplineStretchAt(const SplineForm& spline, std::size_t stretch);
// Each stretch as straight lines near enough to it to draw and to point at.
inline constexpr std::size_t kLinesPerStretch = 16;
[[nodiscard]] std::array<Vec3d, kLinesPerStretch + 1> SplineStretchLines(const CubicBezier& stretch);

enum class SplineGripPart : std::uint8_t
{
    Point,
    Arrive,
    Leave,
};

// What a pointer takes hold of: a point, or the end of one of its handles.
struct SplineGrip
{
    std::size_t Knot = 0;
    SplineGripPart Part = SplineGripPart::Point;
};

// A handle only where a stretch is there to bend.
[[nodiscard]] std::vector<SplineGrip> SplineGrips(const SplineForm& spline);
// A handle of no length is where the straight one it stands for ends.
[[nodiscard]] Vec3d SplineGripPlace(const SplineForm& spline, const SplineGrip& grip);
// A handle takes the one across from it along, unless it moves `alone` or the two make a corner. Put back on its point it
// has no length.
[[nodiscard]] SplineForm WithGripAt(SplineForm spline, const SplineGrip& grip, const Vec3d& place, bool alone);

// Smooth, the point that was last is bent so that the curve runs on through it, unless it has handles.
[[nodiscard]] SplineForm WithPointAdded(SplineForm spline, const Vec3d& place, bool smooth);
// Whether the way turns at once at some point, by more than a few degrees.
[[nodiscard]] bool HasSharpCorner(const SplineForm& spline);

// On from the last, as far as the last is from the one before.
[[nodiscard]] SplineForm WithPointAfterLast(SplineForm spline);
// A point on the stretch at `t`, the curve where it was.
[[nodiscard]] SplineForm WithPointWithin(SplineForm spline, std::size_t stretch, float t);
[[nodiscard]] SplineForm WithoutPoint(SplineForm spline, std::size_t knot);

// Warns of each spline of the open documents that passes through a portal.
void ReportSplineProblems(WorldDocument& world, std::vector<ContentRiskRecord>& records);
