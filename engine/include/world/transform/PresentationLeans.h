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
struct PresentationTime;

// A World resource, local to this machine: the drawn bodies turning upright after a link that tilts
// world up carried them (docs/gameplay/relocation.md, "Righting a body"). It writes the lean each is
// drawn with to its WorldTransformHistory.
class PresentationLeans
{
public:
    // Past it a body stands upright at once.
    static constexpr std::size_t kMostBodies = 64;

    PresentationLeans()
    {
        Bodies.reserve(kMostBodies);
        Leaning_.reserve(kMostBodies);
    }

    // Once a frame, after its ticks and before anything reads a drawn pose. `duration` is the seconds
    // a body takes; with none, every body stands at once.
    void Advance(World& world, const PresentationTime& now, double duration);

    // Once a frame; logs each end of a run of frames with bodies past a limit.
    void ReportRefusals(Logger& log);

    // Those the last Advance drew leaning.
    [[nodiscard]] std::span<const EntityId> Leaning() const { return Leaning_; }
    [[nodiscard]] std::size_t Following() const { return Bodies.size(); }
    // Bodies that stood at once for want of room, since the start.
    [[nodiscard]] std::uint64_t Refused() const { return Refused_; }

private:
    struct RightedBody
    {
        EntityId Entity;
        // Of the last crossing followed.
        std::uint32_t Serial = 0;
        LeanFollower Follower;
    };

    void FollowThrough(World& world, const FrameRelocation& relocation, const PresentationTime& now, double duration);
    [[nodiscard]] RightedBody* BodyFor(World& world, const FrameRelocation& relocation);
    void Refuse();

    // Writes the frame's lean; false once `body` stands upright.
    [[nodiscard]] bool Ease(World& world, RightedBody& body, const PresentationTime& now, double duration);

    std::vector<RightedBody> Bodies;
    std::vector<EntityId> Leaning_;
    std::uint64_t Refused_ = 0;
    std::uint64_t RefusedSinceReport = 0;
    RepeatedFailureLog Overload;
};

// Advances the World's leans, adding the resource with the first body that needs one.
void AdvancePresentationLeans(World& world, const PresentationTime& now, double duration, Logger& log);

// After the frame is extracted: gives what is parented under a leaning body the WorldTransform it would
// have had with the body upright, so no tick reads the lean. `visible` is what presentation propagated.
void TakeLeansOffDescendants(World& world, const StoragePartitionSet& visible, double alpha);
