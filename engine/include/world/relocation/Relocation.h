#pragma once

#include <ecs/EntityId.h>
#include <math/Quat.h>
#include <math/Vec.h>
#include <math/geometry/3d/Transform3d.h>
#include <world/GravityFrameChanges.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

class World;
struct TimedCrossing;

struct RigidRelocation
{
    // Old space to new space; unit scale.
    Transform3f Mapping = Transform3f::Identity();
    // Velocity goes through Mapping, the body through PoseMapping, which keeps it standing.
    std::optional<Transform3f> PoseMapping{};
    // What turns an aim, in the world; Mapping's rotation unless given (docs/gameplay/relocation.md, "Aim").
    std::optional<Quatf> AimRotation{};
    // Given, each member's gravity goes through Mapping with it, and this is what is said to have done it. A root without
    // a gravity frame is given one when Mapping tilts its up off the World's. Nothing then changes in their own axes, so
    // AimRotation is not given, and PoseMapping only to put the root elsewhere: its turn is Mapping's.
    std::optional<GravityFrameCause> GravityCarriedBy{};
    // Where in the fixed tick it crossed, 0 to 1; zero outside a tick.
    float TickFraction = 0.0f;
};

enum class RelocationOutcome : std::uint8_t
{
    Relocated,
    Gone,
    Parented,
    NotRigid,
    Refused,
};

struct RelocationResult
{
    RelocationOutcome Outcome = RelocationOutcome::Relocated;
    // The refusing component's stable name.
    std::string_view Component{};
    std::uint32_t Serial = 0;
    // The root first, then its descendants: everything relocated.
    std::vector<EntityId> Group{};
};

// Owner thread, outside any query. Nothing changes when it refuses.
RelocationResult RelocateEntity(World& world, EntityId root, const RigidRelocation& relocation);

enum class PlacementOutcome : std::uint8_t
{
    Placed,
    Gone,
    // A child is placed by its parent.
    Parented,
    NoTransform,
};

// Puts a root at `position` without carrying it through a mapping or crossing
// what lies between: it and its descendants move by the same offset, their
// presentation history snaps, the Mirrors rules tell each backend, and a focus
// that follows the root moves with it (docs/zone/membership.md, "Placement").
// Owner thread, outside any query.
PlacementOutcome PlaceEntity(World& world, EntityId root, const Vec3d& position);

// A World resource: the frame's relocations in order, emptied at the end of the
// frame (docs/gameplay/relocation.md, "FrameRelocations").
struct FrameRelocation
{
    EntityId Entity{};
    // The root it moved with, itself for the root. A group is recorded together, its root first.
    EntityId Root{};
    std::uint32_t Serial = 0;
    Transform3f Mapping = Transform3f::Identity();
    // What its pose went through: Mapping, unless it was kept standing.
    Transform3f PoseMapping = Transform3f::Identity();
    // What turned its aim, measured in its own gravity frame.
    Quatf AimTurnInFrame = Quatf::Identity();
    // Its world pose before the relocation.
    Transform3f Before = Transform3f::Identity();
    // The root's own up before: whether the mapping tilts the body is asked about it. No default, so leaving it out is a
    // compile warning, which the presets make an error.
    Vec3d Up;
    float TickFraction = 0.0f;
    // Written by Record: the ticks the clock has run once the capture that takes this pose is made.
    std::uint64_t Tick = 0;
};

// A tilted crossing of a body kept standing that another machine moves, as its authority told of it.
struct MirroredCrossing
{
    EntityId Entity{};
    std::uint32_t Serial = 0;
    // RelocationSerial::LeanTurn.
    Quatf LeanTurn = Quatf::Identity();
    // The body's rotation in the world as it is drawn last before the crossing and first past it.
    Quatf RotationBefore = Quatf::Identity();
    Quatf RotationAfter = Quatf::Identity();
    // Written by RecordMirrored, as FrameRelocation's: the capture that first draws the body past it.
    std::uint64_t Tick = 0;
};

class FrameRelocations
{
public:
    void Record(const FrameRelocation& relocation)
    {
        Entries.push_back(relocation);
        Entries.back().Tick = TicksRun + 1;
        MostInAFrame = std::max(MostInAFrame, Entries.size());
    }
    // In the tick the body is first drawn past it.
    void RecordMirrored(const MirroredCrossing& crossing)
    {
        MirroredEntries.push_back(crossing);
        MirroredEntries.back().Tick = TicksRun + 1;
    }
    void Clear()
    {
        Entries.clear();
        MirroredEntries.clear();
    }
    void SetTicksRun(std::uint64_t ticks) { TicksRun = ticks; }
    // The index of the tick under way.
    [[nodiscard]] std::uint64_t CurrentTick() const { return TicksRun; }
    // A prediction replay drops the relocations it re-derived.
    void DropAfter(std::size_t count)
    {
        if (count < Entries.size())
            Entries.resize(count);
    }
    [[nodiscard]] std::span<const FrameRelocation> All() const { return Entries; }
    // The relocation that gave `entity` its `serial`; null when none this frame did.
    [[nodiscard]] const FrameRelocation* Find(EntityId entity, std::uint32_t serial) const;
    [[nodiscard]] std::span<const MirroredCrossing> Mirrored() const { return MirroredEntries; }
    [[nodiscard]] const MirroredCrossing* FindMirrored(EntityId entity, std::uint32_t serial) const;
    [[nodiscard]] std::size_t HighWater() const { return MostInAFrame; }

private:
    std::vector<FrameRelocation> Entries;
    std::vector<MirroredCrossing> MirroredEntries;
    std::size_t MostInAFrame = 0;
    std::uint64_t TicksRun = 0;
};

// `relocation` as a pose drawn on the entity eases from it, on the simulation clock.
[[nodiscard]] TimedCrossing TimedCrossingOf(const FrameRelocation& relocation, double tickSeconds);
[[nodiscard]] TimedCrossing TimedCrossingOf(const MirroredCrossing& crossing, double tickSeconds);

// A body carried whole, as a crate is or a character whose gravity went along, has nothing to come upright from.
[[nodiscard]] bool NeedsRighting(const FrameRelocation& relocation);

void RecordMirroredCrossing(World& world, const MirroredCrossing& crossing);

// The host calls the first after each tick with the ticks the clock has run, and the second at
// the end of the frame (docs/gameplay/relocation.md, "FrameRelocations").
void SetFrameRelocationsTicksRun(World& world, std::uint64_t ticks);
void ClearFrameRelocations(World& world);
