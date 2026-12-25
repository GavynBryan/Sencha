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
// Read it through world/transform/PresentationPose.h.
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
    // The root's own up before the crossing. A link that carries gravity has turned the live one already.
    Vec3d CrossingRootUpBefore = Vec3d::Up();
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
    // The root's own up as it was before the relocation.
    Vec3d RootUpBefore = Vec3d::Up();
};

// The rigid mapping of the crossing `history` is Carrying or Crossing.
[[nodiscard]] Transform3f CrossingMappingOf(const WorldTransformHistory& history);

// A relocation at `tickFraction` of the tick the next capture closes. A second one
// before that capture composes with the first, whose RootUpBefore stays.
void CarryWorldTransformHistory(WorldTransformHistory& history, const PoseCarry& carry, float tickFraction);

// Moves a parentless root just spawned to `position`, and `rotation` when given,
// and gives it a history snapped there, so it is drawn between ticks from here
// on without streaking from wherever its prefab was built.
void PlaceSpawnedRoot(World& world, EntityId root, const Vec3d& position, std::optional<Quatf> rotation);

// Draws `history` upright from here on.
void EndRighting(WorldTransformHistory& history);
