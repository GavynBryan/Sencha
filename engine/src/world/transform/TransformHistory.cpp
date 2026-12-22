#include <world/transform/TransformHistory.h>

#include <ecs/Query.h>
#include <ecs/StoragePartitionSet.h>
#include <math/geometry/3d/RigidMapping.h>
#include <world/SimulationAuthority.h>
#include <world/transform/PresentationOffset.h>
#include <world/transform/TransformComponents.h>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <utility>

namespace
{
Transform3f CrossingOf(const WorldTransformHistory& history)
{
    return Transform3f{ history.CrossingTranslation, history.CrossingRotation, Vec3d::One() };
}

Transform3f CarriedAcross(const WorldTransformHistory& history, const Transform3f& pose)
{
    return Transform3f{ CrossingOf(history).TransformPoint(pose.Position), history.CrossingTurn * pose.Rotation,
                        pose.Scale };
}

float BlendFraction(double alpha)
{
    return alpha <= 0.0 ? 0.0f : (alpha >= 1.0 ? 1.0f : static_cast<float>(alpha));
}

bool DrawnBeforeCrossing(const WorldTransformHistory& history, float t)
{
    return history.State == HistoryState::Crossing && t < history.CrossedAt;
}

bool IsSnapping(HistoryState state)
{
    return state == HistoryState::Snapping || state == HistoryState::SnappingCounted;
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

void Roll(WorldTransformHistory& history, const Transform3f& pose, bool snapAll)
{
    if (snapAll || IsSnapping(history.State))
    {
        EndRighting(history);
        history.Previous = pose;
        history.Current = pose;
        history.State = HistoryState::Steady;
        return;
    }
    history.Previous = history.State == HistoryState::Carrying ? CarriedAcross(history, history.Current) : history.Current;
    history.Current = pose;
    history.State = history.State == HistoryState::Carrying ? HistoryState::Crossing : HistoryState::Steady;
}

// Before any capture ends a parent's snap.
void SnapWithParents(World& world, const StoragePartitionSet& partitions)
{
    if (!world.IsRegistered<Parent>())
        return;
    const World& readable = world;
    Query<Write<WorldTransformHistory>, Read<Parent>> query(world);
    query.ForEachChunkIn(partitions, [&readable](auto& view)
    {
        auto histories = view.template Write<WorldTransformHistory>();
        const auto parents = view.template Read<Parent>();
        for (uint32_t row = 0; row < view.Count(); ++row)
            if (!IsSnapping(histories[row].State) && SnapsAtNextCapture(readable, parents[row].Entity))
                histories[row].State = HistoryState::Snapping;
    });
}
} // namespace

void CaptureWorldTransformHistory(World& world,
                                  const StoragePartitionSet& partitions,
                                  bool snapAll)
{
    if (!world.IsRegistered<WorldTransformHistory>() || !world.IsRegistered<WorldTransform>())
        return;

    SnapWithParents(world, partitions);
    Query<Write<WorldTransformHistory>, Read<WorldTransform>> query(world);
    query.ForEachChunkIn(partitions, [snapAll](auto& view)
    {
        auto histories = view.template Write<WorldTransformHistory>();
        const auto worlds = view.template Read<WorldTransform>();

        for (uint32_t row = 0; row < view.Count(); ++row)
            Roll(histories[row], worlds[row].Value, snapAll);
    });
}

void SettleWorldTransformHistory(World& world, const StoragePartitionSet& partitions)
{
    if (!world.IsRegistered<WorldTransformHistory>())
        return;

    Query<Write<WorldTransformHistory>> query(world);
    query.ForEachChunkIn(partitions, [](auto& view)
    {
        for (WorldTransformHistory& history : view.template Write<WorldTransformHistory>())
        {
            EndRighting(history);
            history.Previous = history.Current;
            if (history.State == HistoryState::Crossing)
                history.State = HistoryState::Steady;
        }
    });
}

void EndRighting(WorldTransformHistory& history)
{
    history.Stance = DrawnStance::Upright;
    history.Lean = {};
}

void CarryWorldTransformHistory(WorldTransformHistory& history, const PoseCarry& carry, float tickFraction)
{
    const float fraction = std::clamp(tickFraction, 0.0f, 1.0f);
    switch (history.State)
    {
    case HistoryState::Snapping:
    case HistoryState::SnappingCounted:
        return;
    case HistoryState::Carrying:
    {
        const Transform3f composed = carry.Mapping * CrossingOf(history);
        history.CrossingRotation = composed.Rotation;
        history.CrossingTranslation = composed.Position;
        history.CrossingTurn = carry.Turn * history.CrossingTurn;
        history.CrossingShift = carry.Mapping.Rotation.RotateVector(history.CrossingShift) + carry.Shift;
        history.CrossedAt = std::max(history.CrossedAt, fraction);
        return;
    }
    case HistoryState::Steady:
    case HistoryState::Crossing:
        history.CrossingRotation = carry.Mapping.Rotation;
        history.CrossingTranslation = carry.Mapping.Position;
        history.CrossingTurn = carry.Turn;
        history.CrossingShift = carry.Shift;
        history.CrossedAt = fraction;
        history.State = HistoryState::Carrying;
        return;
    }
}

void RequestTransformHistorySnap(World& world, EntityId entity)
{
    if (!world.IsRegistered<WorldTransformHistory>())
        return;
    WorldTransformHistory* history = world.TryGet<WorldTransformHistory>(entity);
    if (history == nullptr || IsSnapping(history->State))
        return;
    history->State = HistoryState::Snapping;
    // A client mirrors the authority's serial; its own snaps are corrections.
    if (!IsSimulationAuthority(world) || !world.IsRegistered<RelocationSerial>())
        return;
    if (RelocationSerial* serial = world.TryGet<RelocationSerial>(entity))
    {
        ++serial->Value;
        history->State = HistoryState::SnappingCounted;
    }
}

void RequestTransformHistorySnapForSerial(World& world, EntityId entity)
{
    if (!world.IsRegistered<WorldTransformHistory>())
        return;
    if (WorldTransformHistory* history = world.TryGet<WorldTransformHistory>(entity))
        history->State = HistoryState::SnappingCounted;
}

bool SnapsAtNextCapture(const WorldTransformHistory& history)
{
    return IsSnapping(history.State);
}

bool SnapsAtNextCapture(const World& world, EntityId entity)
{
    while (world.IsAlive(entity))
    {
        const WorldTransformHistory* history = world.TryGetIfRegistered<WorldTransformHistory>(entity);
        if (history != nullptr && IsSnapping(history->State))
            return true;
        const Parent* parent = world.TryGetIfRegistered<Parent>(entity);
        if (parent == nullptr)
            return false;
        entity = parent->Entity;
    }
    return false;
}

void PlaceSpawnedRoot(World& world, EntityId root, const Vec3d& position, std::optional<Quatf> rotation)
{
    const auto place = [&](Transform3f& pose) {
        pose.Position = position;
        if (rotation)
            pose.Rotation = *rotation;
    };
    if (LocalTransform* local = world.TryGet<LocalTransform>(root))
        place(local->Value);
    if (WorldTransform* placed = world.TryGet<WorldTransform>(root))
        place(placed->Value);
    if (!world.HasComponent<WorldTransformHistory>(root))
        world.AddComponent<WorldTransformHistory>(root, WorldTransformHistory{});
    RequestTransformHistorySnap(world, root);
}

namespace
{
// A chain this deep is a cycle, which propagation refuses to order.
constexpr int kMaxPresentationDepth = 64;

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

using HistoryResolver = Transform3f (*)(const WorldTransformHistory&, double);

PresentationSample PresentationSampleAt(const World& world, EntityId entity, double alpha, HistoryResolver resolve,
                                        int depth)
{
    if (!entity.IsValid() || !world.IsAlive(entity))
        return {};
    if (world.IsRegistered<WorldTransformHistory>())
    {
        if (const WorldTransformHistory* history = world.TryGet<WorldTransformHistory>(entity))
        {
            const std::uint32_t serial = RelocationSerialOf(world, entity);
            return { resolve(*history, alpha),
                     DrawnBeforeLatestJump(*history, BlendFraction(alpha)) ? serial - 1u : serial };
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
        const PresentationSample above = PresentationSampleAt(world, parent->Entity, alpha, resolve, depth + 1);
        return { above.Pose * InheritedPresentationOffset(world, entity, parent->Entity) * local->Value,
                 above.Serial };
    }
    if (world.IsRegistered<WorldTransform>())
    {
        if (const WorldTransform* transform = world.TryGet<WorldTransform>(entity))
            return { transform->Value, RelocationSerialOf(world, entity) };
    }
    return {};
}
} // namespace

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

Transform3f PresentationPoseOf(const World& world, EntityId entity, double alpha)
{
    return PresentationSampleOf(world, entity, alpha).Pose;
}

PresentationSample PresentationSampleOf(const World& world, EntityId entity, double alpha)
{
    return PresentationSampleAt(world, entity, alpha, &ResolvePresentationPose, 0);
}

PresentationSample SettledPresentationSampleOf(const World& world, EntityId entity, double alpha)
{
    return PresentationSampleAt(world, entity, alpha, &ResolveSettledPresentationPose, 0);
}

bool IsDrawnBeforeTiltingCrossing(const World& world, EntityId entity, double alpha)
{
    const WorldTransformHistory* history = world.TryGetIfRegistered<WorldTransformHistory>(entity);
    return history != nullptr && DrawnBeforeCrossing(*history, BlendFraction(alpha))
        && !KeepsWorldUp(history->CrossingRotation);
}

namespace
{
Vec3d ResolveSettledPresentationPosition(const WorldTransformHistory& history, double alpha)
{
    const float t = BlendFraction(alpha);
    // Only a frame drawn between an out-of-tick relocation and the next capture sees Carrying.
    if (history.State == HistoryState::Carrying)
        return CrossingOf(history).TransformPoint(
                   Vec3d::Lerp(history.Previous.Position, history.Current.Position, t))
            + history.CrossingShift;
    if (history.State != HistoryState::Crossing)
        return Vec3d::Lerp(history.Previous.Position, history.Current.Position, t);

    const Vec3d along =
        Vec3d::Lerp(history.Previous.Position, history.Current.Position - history.CrossingShift, t);
    if (t < history.CrossedAt)
        return InverseRigidMapping(CrossingOf(history)).TransformPoint(along);
    return along + history.CrossingShift * DrawnSinceCrossing(history, t);
}

// The lean takes back the crossing's whole shift from the start, and the settled pose is still making it.
PoseLean LeanDrawn(const WorldTransformHistory& history, double alpha)
{
    PoseLean lean = history.Lean;
    if (!lean.IsSettled())
        lean.Offset += ShiftNotYetDrawn(history, alpha);
    return lean;
}
} // namespace

Transform3f ResolvePresentationPose(const WorldTransformHistory& history, double alpha)
{
    const Transform3f settled = ResolveSettledPresentationPose(history, alpha);
    if (history.Stance == DrawnStance::Upright)
        return settled;
    const PoseLean lean = LeanDrawn(history, alpha);
    return lean.IsSettled() ? settled : LeanedPose(settled, lean);
}

Transform3f ResolveSettledPresentationPose(const WorldTransformHistory& history, double alpha)
{
    const float t = BlendFraction(alpha);
    Transform3f drawn = Transform3f::Interpolate(history.Previous, history.Current, t);
    drawn.Position = ResolveSettledPresentationPosition(history, alpha);
    if (history.State == HistoryState::Carrying)
        drawn.Rotation = history.CrossingTurn * drawn.Rotation;
    else if (DrawnBeforeCrossing(history, t))
        drawn.Rotation = history.CrossingTurn.Conjugate() * drawn.Rotation;
    return drawn;
}

Vec3d ResolvePresentationPosition(const WorldTransformHistory& history, double alpha)
{
    const Vec3d settled = ResolveSettledPresentationPosition(history, alpha);
    return history.Stance == DrawnStance::Upright ? settled : settled + LeanDrawn(history, alpha).Offset;
}

Vec3d ShiftNotYetDrawn(const WorldTransformHistory& history, double alpha)
{
    const float t = BlendFraction(alpha);
    if (history.State != HistoryState::Crossing || t < history.CrossedAt)
        return Vec3d::Zero();
    return history.CrossingShift * (1.0f - DrawnSinceCrossing(history, t));
}
