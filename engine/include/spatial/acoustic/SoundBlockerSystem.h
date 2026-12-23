#pragma once

#include <ecs/CachedQuery.h>
#include <math/Quat.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/spatial/BoundsTree.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsTypes.h>
#include <physics/components/PhysicsBodyLink.h>
#include <spatial/acoustic/BlockerMeasure.h>
#include <spatial/acoustic/SoundBlocker.h>
#include <zone/ZoneId.h>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

class AcousticZones;
class PhysicsWorld;
struct PostFixedContext;

// The most rectangles of openings measured in one tick. The rest wait, and sound goes by what they last measured.
inline constexpr std::size_t kMostMeasuredATick = 32;

// Keeps AcousticZones up to date with what stands in the openings: measures each again that a SoundBlocker's
// body moved in, came to or left.
class SoundBlockerSystem
{
public:
    explicit SoundBlockerSystem(const PhysicsWorld& bodies)
        : Bodies(&bodies)
        , Queries(bodies)
    {
    }

    void PostFixed(PostFixedContext& context);
    void Update(World& world);

    // Rectangles that wait to be measured.
    [[nodiscard]] std::size_t Waiting() const { return ToMeasure.size(); }

private:
    struct Blocker
    {
        EntityId Entity;
        PhysicsBodyId Body;
        float Decibels = 0.0f;
        Quatf Rotation;
        Aabb3d Bounds;
    };
    // One of the two ways through a rectangle. Good for as long as the zones attached are the same.
    struct Rectangle
    {
        ZoneId Zone;
        const AcousticWay* Way = nullptr;
        bool IsWaiting = false;
    };

    [[nodiscard]] static bool HasMoved(const Blocker& before, const Blocker& now);
    [[nodiscard]] static bool Touches(const Blocker& blocker, const AcousticWay& way);

    void FindBlockers(World& world);
    void FindRectangles(const AcousticZones& zones);
    void AskForChanged();
    void AskForTouched(const Blocker& blocker);
    void AskFor(Rectangle& rectangle);
    [[nodiscard]] AcousticLoss Measure(const AcousticZones& zones, const Rectangle& rectangle);

    const PhysicsWorld* Bodies;
    PhysicsQueries Queries;
    CachedQuery<Query<Read<SoundBlocker>, Read<PhysicsBodyLink>>> Linked;
    // Both in order of entity. Blockers are as they were when they last moved far enough to matter.
    std::vector<Blocker> Blockers;
    std::vector<Blocker> Found;
    std::uint64_t ZonesVersion = 0;
    std::vector<Rectangle> Rectangles;
    BoundsTree RectanglesByPlace;  // each with the space a blocker of it stands in
    std::deque<std::size_t> ToMeasure;  // places in Rectangles, longest waiting first
    std::vector<StandingBlocker> Standing;
};
