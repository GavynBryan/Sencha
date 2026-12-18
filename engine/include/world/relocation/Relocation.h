#pragma once

#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <math/geometry/3d/Transform3d.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

class World;

struct RigidRelocation
{
    // Old space to new space; unit scale.
    Transform3f Mapping = Transform3f::Identity();
    // Velocity and aim go through Mapping, the body through PoseMapping, which keeps it standing.
    std::optional<Transform3f> PoseMapping{};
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
    std::uint32_t Serial = 0;
    Transform3f Mapping = Transform3f::Identity();
    // What its pose went through: Mapping, unless it was kept standing.
    Transform3f PoseMapping = Transform3f::Identity();
    // Its world pose before the relocation.
    Transform3f Before = Transform3f::Identity();
    float TickFraction = 0.0f;
    // Written by Record: the frame's ticks finished before it.
    std::uint32_t TicksBefore = 0;
};

class FrameRelocations
{
public:
    void Record(const FrameRelocation& relocation)
    {
        Entries.push_back(relocation);
        Entries.back().TicksBefore = FinishedTicks;
        MostInAFrame = std::max(MostInAFrame, Entries.size());
    }
    void Clear()
    {
        Entries.clear();
        FinishedTicks = 0;
    }
    void FinishTick() { ++FinishedTicks; }
    // How many ticks finished after the one `relocation` was made in.
    [[nodiscard]] std::uint32_t TicksSince(const FrameRelocation& relocation) const
    {
        return FinishedTicks > relocation.TicksBefore ? FinishedTicks - relocation.TicksBefore - 1 : 0;
    }
    // A prediction replay drops the relocations it re-derived.
    void DropAfter(std::size_t count)
    {
        if (count < Entries.size())
            Entries.resize(count);
    }
    [[nodiscard]] std::span<const FrameRelocation> All() const { return Entries; }
    [[nodiscard]] std::size_t HighWater() const { return MostInAFrame; }

private:
    std::vector<FrameRelocation> Entries;
    std::size_t MostInAFrame = 0;
    std::uint32_t FinishedTicks = 0;
};

// The host calls the first after each of a frame's ticks and the second at its end.
void FinishFrameRelocationsTick(World& world);
void ClearFrameRelocations(World& world);
