#include "document/SplineAuthoring.h"

#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/PortalCrossing.h"
#include "document/WorldDocument.h"

#include <ecs/World.h>
#include <math/Angle.h>
#include <spline/Spline.h>
#include <zone/ContentRiskRecord.h>

#include <algorithm>
#include <cmath>
#include <span>
#include <utility>

namespace
{
constexpr Vec3d kFirstStretch{ 0.0f, 0.0f, -2.0f };
constexpr float kShortestHandle = 1e-3f; // metres

bool HasHandle(const Vec3d& handle) { return handle.SqrMagnitude() > 0.0f; }

bool ArrivesSomewhere(const SplineForm& spline, std::size_t knot) { return spline.Knots.size() > 1 && (knot > 0 || spline.Closed); }

bool LeavesForSomewhere(const SplineForm& spline, std::size_t knot)
{
    return spline.Knots.size() > 1 && (knot + 1 < spline.Knots.size() || spline.Closed);
}

std::size_t KnotBefore(const SplineForm& spline, std::size_t knot)
{
    return (knot + spline.Knots.size() - 1) % spline.Knots.size();
}

// Straight on through: neither has any length, or they lie along one line with the point between.
bool RunsThrough(const SplineKnot& knot)
{
    if (!HasHandle(knot.Arrive) && !HasHandle(knot.Leave))
        return true;
    constexpr float kStraight = 1e-3f; // the sine of the bend
    const float lengths = knot.Arrive.Magnitude() * knot.Leave.Magnitude();
    return knot.Arrive.Dot(knot.Leave) < 0.0f && knot.Arrive.Cross(knot.Leave).Magnitude() <= kStraight * lengths;
}

bool PassesThroughPortal(const SplineForm& spline, const Transform3f& toWorld, std::span<const ApertureFrame> portals)
{
    for (std::size_t stretch = 0; stretch < SplineStretchCount(spline); ++stretch)
    {
        const auto places = SplineStretchLines(SplineStretchAt(spline, stretch));
        for (std::size_t i = 1; i < places.size(); ++i)
            if (CrossesAny(portals, toWorld.TransformPoint(places[i - 1]), toWorld.TransformPoint(places[i])))
                return true;
    }
    return false;
}

void BendThrough(SplineKnot& knot, const Vec3d& before, const Vec3d& after)
{
    const Vec3d way = after - before;
    if (way.Magnitude() <= kShortestHandle)
        return;
    const Vec3d along = way.Normalized();
    knot.Arrive = -along * ((knot.Position - before).Magnitude() / 3.0f);
    knot.Leave = along * ((after - knot.Position).Magnitude() / 3.0f);
}
} // namespace

std::optional<SplineForm> SplineFormOf(const World& world, EntityId entity)
{
    const Spline* spline = world.TryGetIfRegistered<Spline>(entity);
    if (spline == nullptr)
        return std::nullopt;
    const std::span<const SplineKnot> knots = SplineKnotsOf(world, entity);
    return SplineForm{ .Knots = { knots.begin(), knots.end() }, .Closed = spline->Closed };
}

void WriteSplineForm(EditorScene& scene, EntityId entity, const SplineForm& spline)
{
    SetSpline(scene.GetRegistry().Components, entity, spline.Knots, spline.Closed);
}

bool IsWithinReach(const SplineForm& spline)
{
    return std::ranges::all_of(spline.Knots, [](const SplineKnot& knot) { return IsWithinReach(knot); });
}

std::size_t SplineStretchCount(const SplineForm& spline)
{
    return spline.Knots.size() < 2 ? 0 : spline.Knots.size() - (spline.Closed ? 0 : 1);
}

CubicBezier SplineStretchAt(const SplineForm& spline, std::size_t stretch)
{
    return SplineStretch(spline.Knots[stretch], spline.Knots[(stretch + 1) % spline.Knots.size()]);
}

std::array<Vec3d, kLinesPerStretch + 1> SplineStretchLines(const CubicBezier& stretch)
{
    std::array<Vec3d, kLinesPerStretch + 1> places;
    for (std::size_t i = 0; i < places.size(); ++i)
        places[i] = stretch.PointAt(static_cast<float>(i) / static_cast<float>(kLinesPerStretch));
    return places;
}

std::vector<SplineGrip> SplineGrips(const SplineForm& spline)
{
    std::vector<SplineGrip> grips;
    for (std::size_t knot = 0; knot < spline.Knots.size(); ++knot)
    {
        grips.push_back({ knot, SplineGripPart::Point });
        if (ArrivesSomewhere(spline, knot))
            grips.push_back({ knot, SplineGripPart::Arrive });
        if (LeavesForSomewhere(spline, knot))
            grips.push_back({ knot, SplineGripPart::Leave });
    }
    return grips;
}

Vec3d SplineGripPlace(const SplineForm& spline, const SplineGrip& grip)
{
    switch (grip.Part)
    {
    case SplineGripPart::Point: break;
    case SplineGripPart::Arrive: return SplineStretchAt(spline, KnotBefore(spline, grip.Knot)).P2;
    case SplineGripPart::Leave: return SplineStretchAt(spline, grip.Knot).P1;
    }
    return spline.Knots[grip.Knot].Position;
}

SplineForm WithGripAt(SplineForm spline, const SplineGrip& grip, const Vec3d& place, bool alone)
{
    SplineKnot& knot = spline.Knots[grip.Knot];
    if (grip.Part == SplineGripPart::Point)
    {
        knot.Position = place;
        return spline;
    }
    const bool arriving = grip.Part == SplineGripPart::Arrive;
    const SplineGrip across{ grip.Knot, arriving ? SplineGripPart::Leave : SplineGripPart::Arrive };
    const bool hasAcross = arriving ? LeavesForSomewhere(spline, grip.Knot) : ArrivesSomewhere(spline, grip.Knot);
    const bool takesAcross = !alone && hasAcross && RunsThrough(knot);
    const float acrossLength = takesAcross ? (SplineGripPlace(spline, across) - knot.Position).Magnitude() : 0.0f;

    const Vec3d pulled = place - knot.Position;
    const float length = pulled.Magnitude();
    (arriving ? knot.Arrive : knot.Leave) = length > kShortestHandle ? pulled : Vec3d::Zero();
    if (takesAcross && length > kShortestHandle)
        (arriving ? knot.Leave : knot.Arrive) = pulled * (-acrossLength / length);
    return spline;
}

SplineForm WithPointAdded(SplineForm spline, const Vec3d& place, bool smooth)
{
    std::vector<SplineKnot>& knots = spline.Knots;
    if (smooth && knots.size() > 1 && !HasHandle(knots.back().Arrive) && !HasHandle(knots.back().Leave))
        BendThrough(knots.back(), knots[knots.size() - 2].Position, place);
    knots.push_back({ .Position = place });
    return spline;
}

bool HasSharpCorner(const SplineForm& spline)
{
    constexpr float kTurnDegrees = 5.0f;
    // Two points in one place have no way between them, so the corner is from the stretch before to the one after.
    std::vector<CubicBezier> stretches;
    for (std::size_t stretch = 0; stretch < SplineStretchCount(spline); ++stretch)
        if (const CubicBezier curve = SplineStretchAt(spline, stretch); HasHandle(curve.P1 - curve.P0) && HasHandle(curve.P3 - curve.P2))
            stretches.push_back(curve);
    const auto turnsSharply = [](const CubicBezier& before, const CubicBezier& after) {
        const Vec3d arriving = before.P3 - before.P2;
        const Vec3d leaving = after.P1 - after.P0;
        return std::atan2(arriving.Cross(leaving).Magnitude(), arriving.Dot(leaving)) > ToRadians(kTurnDegrees);
    };
    return std::ranges::adjacent_find(stretches, turnsSharply) != stretches.end()
        || (spline.Closed && !stretches.empty() && turnsSharply(stretches.back(), stretches.front()));
}

SplineForm WithPointAfterLast(SplineForm spline)
{
    const std::vector<SplineKnot>& knots = spline.Knots;
    if (knots.empty())
        return WithPointAdded(std::move(spline), Vec3d::Zero(), false);
    const Vec3d stretch = knots.size() > 1 ? knots.back().Position - knots[knots.size() - 2].Position : kFirstStretch;
    const Vec3d place = knots.back().Position + stretch;
    return WithPointAdded(std::move(spline), place, false);
}

SplineForm WithPointWithin(SplineForm spline, std::size_t stretch, float t)
{
    SplineKnot& from = spline.Knots[stretch];
    SplineKnot& to = spline.Knots[(stretch + 1) % spline.Knots.size()];
    const auto [before, after] = SplineStretchAt(spline, stretch).SplitAt(t);
    const bool joins = stretch + 1 == spline.Knots.size();
    SplineKnot within{ .Position = before.P3,
                       .RollDegrees = std::lerp(from.RollDegrees, SplineRollAtEnd(from, to, joins), t) };
    // One with no handles is straight, and stays so without any.
    if (HasHandle(from.Leave) || HasHandle(to.Arrive))
    {
        from.Leave = before.P1 - before.P0;
        within.Arrive = before.P2 - before.P3;
        within.Leave = after.P1 - after.P0;
        to.Arrive = after.P2 - after.P3;
    }
    spline.Knots.insert(spline.Knots.begin() + static_cast<std::ptrdiff_t>(stretch) + 1, within);
    return spline;
}

SplineForm WithoutPoint(SplineForm spline, std::size_t knot)
{
    spline.Knots.erase(spline.Knots.begin() + static_cast<std::ptrdiff_t>(knot));
    return spline;
}

void ReportSplineProblems(WorldDocument& world, std::vector<ContentRiskRecord>& records)
{
    for (const EditorDocument* document : world.OpenDocuments())
    {
        const EditorScene& scene = document->GetScene();
        const World& components = document->GetRegistry().Components;
        const std::vector<ApertureFrame> portals = PortalFramesOf(*document);
        if (portals.empty() || !components.IsRegistered<Spline>())
            continue;
        components.ForEachComponent<Spline>([&](EntityId entity, const Spline&) {
            const Transform3f* toWorld = scene.TryGetWorldTransform(entity);
            if (toWorld == nullptr || !PassesThroughPortal(*SplineFormOf(components, entity), *toWorld, portals))
                return;
            records.push_back({ .Severity = ContentRiskSeverity::Warning,
                                .Kind = ContentRiskSourceKind::Entity,
                                .SourceId = scene.PersistentIdOf(entity).Value,
                                .RuleId = "spline.through_portal",
                                .Message = "The spline passes through a portal. What follows it does not." });
        });
    }
}
