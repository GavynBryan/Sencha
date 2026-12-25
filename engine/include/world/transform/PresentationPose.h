#pragma once

#include <ecs/EntityId.h>
#include <math/geometry/3d/Transform3d.h>
#include <world/transform/PoseLean.h>

#include <cstdint>
#include <optional>

class World;
struct WorldTransformHistory;

// For what is drawn on a body or attached to it, ask PresentationPoseOf. For aiming, placing a view or
// measuring from the body, ask PlacedPoseOf: the same pose without the lean of a body still turning upright
// after a tilted link (docs/gameplay/relocation.md, "Which pose to ask for").

// The pose `entity` is drawn at this frame: its history blended at `alpha` when
// it carries one; otherwise its local transform composed onto its parent's
// drawn pose; its WorldTransform when it has no local transform; identity when
// it has none of them. Read-only and valid at any point after the frame's ticks.
[[nodiscard]] Transform3f PresentationPoseOf(const World& world, EntityId entity, double alpha);
[[nodiscard]] Transform3f PlacedPoseOf(const World& world, EntityId entity, double alpha);

// A pose and the RelocationSerial it is drawn after: that of the
// entity deciding it, one behind while that entity is still drawn from before
// its latest jump (docs/core-systems-map.md, "Pose discontinuities").
struct PresentationSample
{
    Transform3f Pose;
    std::uint32_t Serial = 0;
    // The pose is from before the entity's latest relocation; its live components are already on the far side.
    bool BeforeLatestJump = false;
};

[[nodiscard]] PresentationSample PresentationSampleOf(const World& world, EntityId entity, double alpha);
[[nodiscard]] PresentationSample PlacedSampleOf(const World& world, EntityId entity, double alpha);

// Whether the two poses of `entity` differ this frame.
[[nodiscard]] bool IsDrawnLeaning(const World& world, EntityId entity);

// Whether nothing moves `entity`: neither it nor anything it hangs from keeps a history of poses.
[[nodiscard]] bool StandsStill(const World& world, EntityId entity);

// The top of `entity`'s chain of parents, itself when it has none: what a
// relocation moves, so the one entity whose side of a link the simulation decides.
[[nodiscard]] EntityId PresentationRootOf(const World& world, EntityId entity);

// The up that root had before the crossing the pose of `entity` is blended over this frame. None when it is
// blended over no crossing.
[[nodiscard]] std::optional<Vec3d> RootUpBeforeCrossing(const World& world, EntityId entity);

// Whether `entity` is still drawn on the near side of a crossing that tilts it, though the look
// it aims with has been turned by that crossing already.
[[nodiscard]] bool IsDrawnBeforeTiltingCrossing(const World& world, EntityId entity, double alpha);

// The same two poses of one history, for a walk that already holds it.
[[nodiscard]] Transform3f ResolvePresentationPose(const WorldTransformHistory& history, double alpha);
[[nodiscard]] Transform3f ResolvePlacedPose(const WorldTransformHistory& history, double alpha);

using PoseResolver = Transform3f (*)(const WorldTransformHistory&, double);

// ResolvePresentationPose's position alone, without blending the rotation.
[[nodiscard]] Vec3d ResolvePresentationPosition(const WorldTransformHistory& history, double alpha);

// `lean`, as eased from a crossing of `history`'s body, off the pose that body is placed at. It takes back the
// whole of the crossing's shift from the start, and the placed pose makes that shift over the rest of the tick.
[[nodiscard]] PoseLean LeanOffPlacedPose(PoseLean lean, const WorldTransformHistory& history, double alpha);
