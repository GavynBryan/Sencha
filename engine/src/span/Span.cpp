#include <span/Span.h>

#include <controller/Aim.h>
#include <ecs/Query.h>
#include <ecs/World.h>
#include <math/geometry/3d/FacingRotation.h>
#include <world/transform/PresentationPose.h>
#include <world/transform/TransformComponents.h>
#include <zone/ResolvedLinks.h>

#include <optional>

namespace
{
// The turn that takes `body` as it is placed to `body` as it is drawn, in world space.
Quatf TurnFromPlacedToDrawn(const World& world, EntityId body, double presentationAlpha)
{
    if (!IsDrawnLeaning(world, body))
        return Quatf::Identity();
    const Quatf placed = PlacedPoseOf(world, body, presentationAlpha).Rotation;
    const Quatf drawn = PresentationPoseOf(world, body, presentationAlpha).Rotation;
    return drawn * placed.Conjugate();
}

// Where `entity`'s aim point is drawn: found on its simulated pose, carried onto its drawn one.
Vec3d DrawnAimPoint(const World& world, EntityId entity, const Vec3d& offset, double presentationAlpha)
{
    const WorldTransform* simulated = world.TryGet<WorldTransform>(entity);
    const Vec3d onPlaced = simulated != nullptr ? AimPointOf(world, entity, offset) - simulated->Value.Position
                                                : Vec3d::Zero();
    return PresentationPoseOf(world, entity, presentationAlpha).Position
         + TurnFromPlacedToDrawn(world, entity, presentationAlpha).RotateVector(onPlaced);
}


// Stretches `local` from `from` to `to`, both in the world, under a parent drawn at `parent`.
void Stretch(Transform3f& local, const Transform3f& parent, const Vec3d& from, const Vec3d& to, float meshLength)
{
    const Quatf unturn = parent.Rotation.Inverse();
    const Vec3d along = unturn.RotateVector(to - from);
    const float length = along.Magnitude();
    if (length < kShortestSpan || meshLength <= 0.0f)
    {
        local.Scale.Z = 0.0f;
        return;
    }
    local.Position = unturn.RotateVector(from - parent.Position) + along * 0.5f;
    local.Rotation = FacingRotation(along / length);
    local.Scale.Z = length / meshLength;
}
} // namespace

std::optional<Vec3d> DrawnSpanEnd(const World& world, const SpanEnd& end, double presentationAlpha)
{
    if (end.Anchor == SpanAnchor::Point)
        return end.Offset;
    if (end.Anchor == SpanAnchor::None || !world.IsAlive(end.Entity))
        return std::nullopt;
    if (end.Anchor == SpanAnchor::Aim)
        return DrawnAimPoint(world, end.Entity, end.Offset, presentationAlpha);
    return PresentationPoseOf(world, end.Entity, presentationAlpha).TransformPoint(end.Offset);
}

Vec3d SpanReachBeforeLinks(const World& world, const Vec3d& from, const Vec3d& to)
{
    const std::optional<LinkContinuation> through =
        ContinueThroughLinks(ActiveLinksOf(world), from, to, LinkEntry::Sight);
    return through ? through->Crossing.Point : to;
}

void PlaceSpans(World& world, double presentationAlpha)
{
    if (!world.IsRegistered<Span>() || !world.IsRegistered<SpanEnds>())
        return;
    const World& reader = world;
    Query<Write<LocalTransform>, Read<Span>, Read<SpanEnds>> spans(world);
    spans.ForEachChunk([&](auto& view) {
        const auto locals = view.template Write<LocalTransform>();
        const auto authored = view.template Read<Span>();
        const auto ends = view.template Read<SpanEnds>();
        for (std::uint32_t i = 0; i < view.Count(); ++i)
        {
            const Parent* parent = reader.TryGet<Parent>(view.Entity(i));
            const Transform3f parentPose = parent != nullptr
                                             ? PresentationPoseOf(reader, parent->Entity, presentationAlpha)
                                             : Transform3f::Identity();
            const std::optional<Vec3d> from = DrawnSpanEnd(reader, ends[i].From, presentationAlpha);
            const std::optional<Vec3d> to = DrawnSpanEnd(reader, ends[i].To, presentationAlpha);
            if (from && to)
                Stretch(locals[i].Value, parentPose, *from, SpanReachBeforeLinks(reader, *from, *to),
                        authored[i].MeshLength);
            else
                locals[i].Value.Scale.Z = 0.0f;
        }
    });
}
