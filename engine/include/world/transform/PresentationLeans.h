#pragma once

#include <core/logging/RepeatedFailureLog.h>
#include <ecs/EntityId.h>
#include <world/transform/PoseLean.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

class Logger;
class StoragePartitionSet;
class World;
struct FrameRelocation;
struct MirroredCrossing;
struct PresentationTime;

// A World resource, local to this machine: the drawn bodies turning upright after a link that tilts
// world up carried them (docs/gameplay/relocation.md, "Righting a body"). It writes the lean each is
// drawn with to its WorldTransformHistory.
class PresentationLeans
{
public:
    // A body and the parts of it that keep a history of their own have room together, or all stand upright at once.
    static constexpr std::size_t kMostBodies = 64;

    PresentationLeans()
    {
        Bodies.reserve(kMostBodies);
        BodiesDrawnLeaning.reserve(kMostBodies);
    }

    // Once a frame, after its ticks and before anything reads a drawn pose. `duration` is the seconds
    // a body takes; with none, every body stands at once.
    void Advance(World& world, const PresentationTime& now, double duration);

    // Once a frame; logs each end of a run of frames with bodies past a limit.
    void ReportRefusals(Logger& log);

    // The bodies the last Advance gave a lean. One followed but not drawn past its crossing yet has none.
    [[nodiscard]] std::span<const EntityId> DrawnLeaning() const { return BodiesDrawnLeaning; }
    [[nodiscard]] std::size_t FollowerCount() const { return Bodies.size(); }
    // Bodies that stood at once for want of room, since the start.
    [[nodiscard]] std::uint64_t Refused() const { return RefusedInAll; }

private:
    struct RightedBody
    {
        EntityId Entity;
        // The root of the body it is of, as the last crossing followed found it.
        EntityId Root;
        // Of the last crossing followed.
        std::uint32_t Serial = 0;
        LeanFollower Follower;
    };

    // `group` is what one relocation moved, its root first.
    void FollowRelocated(World& world, std::span<const FrameRelocation> group, const PresentationTime& now,
                         double duration);
    // The body and each part below it with a history of its own: only the body's crossing is told of.
    void FollowMirrored(World& world, const MirroredCrossing& crossing, const PresentationTime& now, double duration);
    void Queue(const World& world, RightedBody& body, EntityId root, const TimedCrossing& crossed,
               const PresentationTime& now, double duration);
    [[nodiscard]] RightedBody* Followed(EntityId entity);
    // Follows each of a body's `members` that keeps a history from here on. False when there is no room for all of
    // them, and then none is followed.
    [[nodiscard]] bool FollowTogether(World& world, std::span<const EntityId> members);
    void KeepLeansOfThoseCrossingAgain(World& world, std::span<const MirroredCrossing> crossings);
    void DropThoseNotRighting(const World& world);
    // Ends the body's righting once nothing is left of it.
    void WriteLean(World& world, RightedBody& body, const PresentationTime& now, double duration);

    // In the order they were first followed.
    std::vector<RightedBody> Bodies;
    std::vector<EntityId> BodiesDrawnLeaning;
    std::uint64_t RefusedInAll = 0;
    std::uint64_t RefusedWhenReported = 0;
    RepeatedFailureLog Overload;
};

// Advances the World's leans, adding the resource with the first body that needs one.
void AdvancePresentationLeans(World& world, const PresentationTime& now, double duration, Logger& log);

// RunExtractionPhase (app/PresentationPhase.h) calls this once a frame is extracted: gives what is parented
// under a leaning body the WorldTransform it would have had with the body upright, so no tick reads the lean.
// `visible` is what presentation propagated.
void TakeLeansOffDescendants(World& world, const StoragePartitionSet& visible, double alpha);
