#pragma once

#include <components/StrideCycle.h>
#include <ecs/CachedQuery.h>
#include <movement/FootfallLog.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/Footfalls.h>
#include <movement/components/MotionChannels.h>

#include <optional>

class StoragePartitionSet;
class World;
struct PostFixedContext;

// Whether a foot came down in the tick `stride` last counted: one does at the start of the stride and one
// half way.
[[nodiscard]] bool Stepped(const StrideCycle& stride);

// Seconds off the ground before coming back to it can be a landing: running over a bump leaves it for less.
inline constexpr float kLeastSecondsFalling = 0.1f;

// What the tick that ended with `support` was, for a character that asked to move at `velocity` and had been
// off the ground for `secondsOffGround`: a landing, a step or neither. Both at once is the landing alone.
[[nodiscard]] std::optional<Footfall> FootfallOf(const Footfalls& authored, float secondsOffGround,
                                                 const SupportState& support, const Vec3d& velocity,
                                                 const StrideCycle& stride);

// Fills the World's FootfallLog. A correction replays ticks before it runs, so none is noted twice.
class FootfallSystem
{
public:
    void PostFixed(PostFixedContext& ctx);

    // Whole-world overload for tests.
    void Step(World& world, float tickSeconds);

private:
    using FootfallQuery = Query<Read<Footfalls>, Write<FootfallState>, Read<StrideCycle>, Read<SupportState>,
                                Read<MotionRequest>>;

    void StepImpl(World& world, const StoragePartitionSet* partitions, float tickSeconds);

    CachedQuery<FootfallQuery> Characters;
};
