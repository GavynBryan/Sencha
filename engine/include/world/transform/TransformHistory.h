#pragma once

#include <ecs/ComponentAnnotations.h>
#include <ecs/ComponentTraits.h>
#include <ecs/EntityId.h>
#include <math/geometry/3d/Transform3d.h>
#include <world/relocation/RelocationSerial.h>
#include <world/transform/PoseLean.h>

#include <cstdint>
#include <optional>
#include <tuple>

class StoragePartitionSet;
class World;

//=============================================================================
// WorldTransformHistory
//
// The two most recent simulated poses of an entity, so rendering can show
// where it is between ticks instead of snapping to the last completed one.
// Simulation runs at a fixed rate that has nothing to do with the display's,
// and a frame usually lands part way through a tick; that fraction arrives as
// PresentationTime::Alpha.
//
// Opt-in per entity. Entities without it extract their live WorldTransform
// exactly as before, which is what keeps this off the cost of static geometry
// and out of editor worlds entirely (it is runtime-only and never serialized).
//
// A snap means there is no previous pose to blend from: a freshly spawned or
// streamed-in entity, or one teleported without a mapping. A relocation through
// a rigid mapping is carried instead (docs/gameplay/relocation.md, "Presenting").
//
// Mesh and shadow-caster extraction consume this; they have to agree or a
// shadow separates from the object casting it. Light extraction does not, so a
// light on a history-carrying entity still steps at the tick rate.
//=============================================================================
enum class HistoryState : std::uint8_t
{
    // The next capture collapses both poses onto the pose it samples.
    Snapping,
    // As Snapping, for a snap that advanced the RelocationSerial.
    SnappingCounted,
    Steady,
    // Relocated since the last capture.
    Carrying,
    // The blend the last capture opened crosses at CrossedAt.
    Crossing,
};

enum class DrawnStance : std::uint8_t
{
    Upright,
    // PresentationLeans follows it, and writes Lean each frame.
    Righting,
};

struct SENCHA_COMPONENT("sencha.world_transform_history") WorldTransformHistory
{
    Transform3f Previous;
    Transform3f Current;
    HistoryState State = HistoryState::Snapping;
    DrawnStance Stance = DrawnStance::Upright;
    // The crossing's PoseCarry: Mapping as the first two, then Turn and Shift.
    Quatf CrossingRotation = Quatf::Identity();
    Vec3d CrossingTranslation = Vec3d::Zero();
    Quatf CrossingTurn = Quatf::Identity();
    Vec3d CrossingShift = Vec3d::Zero();
    float CrossedAt = 0.0f;
    // Read only while Righting (docs/gameplay/relocation.md, "Righting a body").
    PoseLean Lean = {};
};

template <>
struct ComponentTraits<WorldTransformHistory>
{
    using DerivedComponents = std::tuple<RelocationSerial>;
};
#if !defined(SENCHA_CODEGEN)
#  include <world/transform/TransformHistory.sencha.h>
#endif

// Roll Current into Previous and sample the entity's world pose. Call once per
// fixed tick, after simulation-domain propagation has produced this tick's
// WorldTransform. snapAll collapses every history, for a frame-wide
// discontinuity where no entity's previous pose is meaningful any more.
void CaptureWorldTransformHistory(World& world,
                                  const StoragePartitionSet& partitions,
                                  bool snapAll);

// Rests every history on its last captured pose, for partitions no tick will capture again
// for now. Left two poses apart, one would swing between them as the frames' alpha does.
void SettleWorldTransformHistory(World& world, const StoragePartitionSet& partitions);

// Collapse one entity's history, for a teleport that the rest of the frame
// should not blend through. Safe to call on an entity without history. A snap
// outranks a carried relocation, whichever was asked for first. On the
// simulation authority it advances the RelocationSerial once per capture and
// records no relocation (docs/gameplay/relocation.md, "RelocationSerial").
void RequestTransformHistorySnap(World& world, EntityId entity);

// A snap for an entity whose RelocationSerial the caller has already set to the new value, as a
// mirror of the authority does: the entity is drawn at the old serial until the next capture.
void RequestTransformHistorySnapForSerial(World& world, EntityId entity);

// Whether the next capture collapses the history: the pose it takes was not
// reached by moving from the previous one.
[[nodiscard]] bool SnapsAtNextCapture(const WorldTransformHistory& history);
// The same for `entity`, which what it is parented under carries along when that snaps.
[[nodiscard]] bool SnapsAtNextCapture(const World& world, EntityId entity);

// How a relocation carries a drawn pose, old space to new: its position through the
// rigid `Mapping`, its rotation by `Turn`, and then `Shift`, made after the crossing.
struct PoseCarry
{
    Transform3f Mapping = Transform3f::Identity();
    Quatf Turn = Quatf::Identity();
    Vec3d Shift = Vec3d::Zero();
};

// A relocation at `tickFraction` of the tick the next capture closes. A second one
// before that capture composes with the first.
void CarryWorldTransformHistory(WorldTransformHistory& history, const PoseCarry& carry, float tickFraction);

// Moves a parentless root just spawned to `position`, and `rotation` when given,
// and gives it a history snapped there, so it is drawn between ticks from here
// on without streaking from wherever its prefab was built.
void PlaceSpawnedRoot(World& world, EntityId root, const Vec3d& position, std::optional<Quatf> rotation);

// Draws `history` upright from here on.
void EndRighting(WorldTransformHistory& history);

// The pose to render, leaning while the entity rights itself. This, `PresentationSampleOf`,
// `ShiftNotYetDrawn` and `IsDrawnBeforeTiltingCrossing` answer from the same side of a crossing.
[[nodiscard]] Transform3f ResolvePresentationPose(const WorldTransformHistory& history,
                                                  double alpha);

// ResolvePresentationPose's position alone, without blending the rotation.
[[nodiscard]] Vec3d ResolvePresentationPosition(const WorldTransformHistory& history, double alpha);

// The pose to render without the lean: the one the entity settles to.
[[nodiscard]] Transform3f ResolveSettledPresentationPose(const WorldTransformHistory& history, double alpha);

// What of a crossing's PoseCarry::Shift the drawn position has still to make:
// zero before the crossing and once the tick it fell in is drawn whole.
[[nodiscard]] Vec3d ShiftNotYetDrawn(const WorldTransformHistory& history, double alpha);

// The pose `entity` is drawn at this frame: its history blended at `alpha` when
// it carries one; otherwise its local transform composed onto its parent's
// drawn pose; its WorldTransform when it has no local transform; identity when
// it has none of them. Read-only and valid at any point after the frame's ticks.
[[nodiscard]] Transform3f PresentationPoseOf(const World& world, EntityId entity,
                                             double alpha);

// The top of `entity`'s chain of parents, itself when it has none: what a
// relocation moves, so the one entity whose side of a link the simulation decides.
[[nodiscard]] EntityId PresentationRootOf(const World& world, EntityId entity);

// The drawn pose and the RelocationSerial it is drawn after: that of the
// entity deciding it, one behind while that entity is still drawn from before
// its latest jump (docs/core-systems-map.md, "Pose discontinuities").
struct PresentationSample
{
    Transform3f Pose;
    std::uint32_t Serial = 0;
};

[[nodiscard]] PresentationSample PresentationSampleOf(const World& world, EntityId entity, double alpha);

// PresentationSampleOf with no entity of the chain leaning: where a camera that rights its own view
// (camera/CameraRightingState.h) is placed, so the view does not lean twice.
[[nodiscard]] PresentationSample SettledPresentationSampleOf(const World& world, EntityId entity, double alpha);

// Whether `entity` is still drawn on the near side of a crossing that tilts it, though the look
// it aims with has been turned by that crossing already.
[[nodiscard]] bool IsDrawnBeforeTiltingCrossing(const World& world, EntityId entity, double alpha);
