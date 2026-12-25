#include <world/transform/PresentationPose.h>

#include <ecs/World.h>
#include <math/geometry/3d/RigidMapping.h>
#include <world/GravityFrame.h>
#include <world/relocation/RelocationSerial.h>
#include <world/transform/PresentationOffset.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHistory.h>

namespace
{
// A chain this deep is a cycle, which propagation refuses to order.
constexpr int kMaxPresentationDepth = 64;

float BlendFraction(double alpha)
{
    return alpha <= 0.0 ? 0.0f : (alpha >= 1.0 ? 1.0f : static_cast<float>(alpha));
}

bool DrawnBeforeCrossing(const WorldTransformHistory& history, float t)
{
    return history.State == HistoryState::Crossing && t < history.CrossedAt;
}

// A snap is drawn once the capture closing its tick takes the new pose.
bool DrawnBeforeLatestJump(const WorldTransformHistory& history, float t)
{
    return history.State == HistoryState::SnappingCounted || DrawnBeforeCrossing(history, t);
}

// The share of the tick after the crossing that is drawn by `t`.
float DrawnSinceCrossing(const WorldTransformHistory& history, float t)
{
    const float left = 1.0f - history.CrossedAt;
    return left > 0.0f ? (t - history.CrossedAt) / left : 1.0f;
}

// Zero before the crossing and once the tick it fell in is drawn whole.
Vec3d ShiftNotYetDrawn(const WorldTransformHistory& history, double alpha)
{
    const float t = BlendFraction(alpha);
    if (history.State != HistoryState::Crossing || t < history.CrossedAt)
        return Vec3d::Zero();
    return history.CrossingShift * (1.0f - DrawnSinceCrossing(history, t));
}

Vec3d ResolvePlacedPosition(const WorldTransformHistory& history, double alpha)
{
    const float t = BlendFraction(alpha);
    // Only a frame drawn between an out-of-tick relocation and the next capture sees Carrying.
    if (history.State == HistoryState::Carrying)
        return CrossingMappingOf(history).TransformPoint(
                   Vec3d::Lerp(history.Previous.Position, history.Current.Position, t))
            + history.CrossingShift;
    if (history.State != HistoryState::Crossing)
        return Vec3d::Lerp(history.Previous.Position, history.Current.Position, t);

    const Vec3d along =
        Vec3d::Lerp(history.Previous.Position, history.Current.Position - history.CrossingShift, t);
    if (t < history.CrossedAt)
        return InverseRigidMapping(CrossingMappingOf(history)).TransformPoint(along);
    return along + history.CrossingShift * DrawnSinceCrossing(history, t);
}

Transform3f PlacedPose(const WorldTransformHistory& history, double alpha)
{
    const float t = BlendFraction(alpha);
    Transform3f placed = Transform3f::Interpolate(history.Previous, history.Current, t);
    placed.Position = ResolvePlacedPosition(history, alpha);
    if (history.State == HistoryState::Carrying)
        placed.Rotation = history.CrossingTurn * placed.Rotation;
    else if (DrawnBeforeCrossing(history, t))
        placed.Rotation = history.CrossingTurn.Conjugate() * placed.Rotation;
    return placed;
}

Transform3f LeaningPose(const WorldTransformHistory& history, double alpha)
{
    const Transform3f placed = PlacedPose(history, alpha);
    const PoseLean lean = LeanOffPlacedPose(history.Lean, history, alpha);
    return lean.IsSettled() ? placed : LeanedPose(placed, lean);
}

Transform3f InheritedPresentationOffset(const World& world, EntityId child, EntityId parent)
{
    if (!world.IsRegistered<InheritsPresentationOffset>() || !world.IsRegistered<PresentationOffset>()
        || !world.HasComponent<InheritsPresentationOffset>(child))
    {
        return Transform3f::Identity();
    }
    const PresentationOffset* offset = world.TryGet<PresentationOffset>(parent);
    return offset != nullptr ? offset->Value : Transform3f::Identity();
}

// The history that decides `entity`'s pose: its own, or that of the nearest thing it hangs from.
const WorldTransformHistory* NearestHistory(const World& world, EntityId entity)
{
    for (int depth = 0; depth <= kMaxPresentationDepth && entity.IsValid() && world.IsAlive(entity); ++depth)
    {
        if (const WorldTransformHistory* history = world.TryGetIfRegistered<WorldTransformHistory>(entity))
            return history;
        const Parent* parent = world.TryGetIfRegistered<Parent>(entity);
        entity = parent != nullptr ? parent->Entity : EntityId{};
    }
    return nullptr;
}

PresentationSample SampleAt(const World& world, EntityId entity, double alpha, PoseResolver resolve, int depth)
{
    if (!entity.IsValid() || !world.IsAlive(entity))
        return {};
    if (world.IsRegistered<WorldTransformHistory>())
    {
        if (const WorldTransformHistory* history = world.TryGet<WorldTransformHistory>(entity))
        {
            const std::uint32_t serial = RelocationSerialOf(world, entity);
            const bool before = DrawnBeforeLatestJump(*history, BlendFraction(alpha));
            return { resolve(*history, alpha), before ? serial - 1u : serial, before };
        }
    }
    // Composed from the inputs: WorldTransform holds whichever domain swept it last.
    const LocalTransform* local =
        world.IsRegistered<LocalTransform>() ? world.TryGet<LocalTransform>(entity) : nullptr;
    if (local != nullptr)
    {
        const Parent* parent = world.IsRegistered<Parent>() ? world.TryGet<Parent>(entity) : nullptr;
        if (parent == nullptr || !parent->Entity.IsValid() || !world.IsAlive(parent->Entity)
            || depth >= kMaxPresentationDepth)
        {
            return { local->Value, RelocationSerialOf(world, entity) };
        }
        const PresentationSample above = SampleAt(world, parent->Entity, alpha, resolve, depth + 1);
        return { above.Pose * InheritedPresentationOffset(world, entity, parent->Entity) * local->Value,
                 above.Serial, above.BeforeLatestJump };
    }
    if (world.IsRegistered<WorldTransform>())
    {
        if (const WorldTransform* transform = world.TryGet<WorldTransform>(entity))
            return { transform->Value, RelocationSerialOf(world, entity) };
    }
    return {};
}
} // namespace

Transform3f PresentationPoseOf(const World& world, EntityId entity, double alpha)
{
    return PresentationSampleOf(world, entity, alpha).Pose;
}

Transform3f PlacedPoseOf(const World& world, EntityId entity, double alpha)
{
    return PlacedSampleOf(world, entity, alpha).Pose;
}

PresentationSample PresentationSampleOf(const World& world, EntityId entity, double alpha)
{
    return SampleAt(world, entity, alpha, &ResolvePresentationPose, 0);
}

PresentationSample PlacedSampleOf(const World& world, EntityId entity, double alpha)
{
    return SampleAt(world, entity, alpha, &ResolvePlacedPose, 0);
}

bool IsDrawnLeaning(const World& world, EntityId entity)
{
    const WorldTransformHistory* history = NearestHistory(world, entity);
    return history != nullptr && history->Stance == DrawnStance::Righting && !history->Lean.IsSettled();
}

bool StandsStill(const World& world, EntityId entity)
{
    return NearestHistory(world, entity) == nullptr;
}

EntityId PresentationRootOf(const World& world, EntityId entity)
{
    if (!world.IsRegistered<Parent>())
        return entity;
    for (int depth = 0; depth < kMaxPresentationDepth; ++depth)
    {
        const Parent* parent = world.TryGet<Parent>(entity);
        if (parent == nullptr || !parent->Entity.IsValid() || !world.IsAlive(parent->Entity))
            return entity;
        entity = parent->Entity;
    }
    return entity;
}

std::optional<Vec3d> RootUpBeforeCrossing(const World& world, EntityId entity)
{
    const WorldTransformHistory* history = NearestHistory(world, entity);
    const bool crosses = history != nullptr && history->State == HistoryState::Crossing;
    return crosses ? std::optional(history->CrossingRootUpBefore) : std::nullopt;
}

bool IsDrawnBeforeTiltingCrossing(const World& world, EntityId entity, double alpha)
{
    const WorldTransformHistory* history = world.TryGetIfRegistered<WorldTransformHistory>(entity);
    if (history == nullptr)
        return false;
    // A snap that set the serial, and with a tilted turn only a mirror's or a correction's. A mirror's is captured in
    // the tick that makes it. A correction's waits for the next, so one that undoes a crossing may hold the pitch for
    // a tick too, when the serial it goes back to is another tilted crossing's.
    if (history->State == HistoryState::SnappingCounted)
    {
        const RelocationSerial* serial = world.TryGetIfRegistered<RelocationSerial>(entity);
        return serial != nullptr && !KeepsOwnUp(serial->LeanTurn);
    }
    if (!DrawnBeforeCrossing(*history, BlendFraction(alpha)))
        return false;
    return NeedsRighting(history->CrossingRotation, history->CrossingTurn, history->CrossingRootUpBefore);
}

Transform3f ResolvePresentationPose(const WorldTransformHistory& history, double alpha)
{
    return history.Stance == DrawnStance::Upright ? PlacedPose(history, alpha) : LeaningPose(history, alpha);
}

Transform3f ResolvePlacedPose(const WorldTransformHistory& history, double alpha)
{
    return PlacedPose(history, alpha);
}

Vec3d ResolvePresentationPosition(const WorldTransformHistory& history, double alpha)
{
    const Vec3d placed = ResolvePlacedPosition(history, alpha);
    return history.Stance == DrawnStance::Upright ? placed
                                                  : placed + LeanOffPlacedPose(history.Lean, history, alpha).Offset;
}

PoseLean LeanOffPlacedPose(PoseLean lean, const WorldTransformHistory& history, double alpha)
{
    if (!lean.IsSettled())
        lean.Offset += ShiftNotYetDrawn(history, alpha);
    return lean;
}
