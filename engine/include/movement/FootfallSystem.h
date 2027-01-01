#pragma once

#include <components/StrideCycle.h>
#include <ecs/CachedQuery.h>
#include <movement/FootfallLog.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/Footfalls.h>

#include <optional>

class StoragePartitionSet;
class World;
struct PostFixedContext;

// Whether the tick `stride` last counted passed the start of the stride or its half way, where feet come down.
[[nodiscard]] bool Stepped(const StrideCycle& stride);

// Seconds without stable ground before coming back to it can be a landing. Running over a bump takes less.
inline constexpr float kLeastSecondsOffGround = 0.1f;

// The landing or the step a character made in the tick, if either, with its Entity left unset. `support` is
// as the tick ended and `secondsOffGround` as it began. A landing on the tick of a step is the landing alone.
[[nodiscard]] std::optional<Footfall> FootfallOf(const Footfalls& authored, float secondsOffGround,
                                                 const SupportState& support, const StrideCycle& stride);

// Said of each tick a character is stepped, by whatever steps it. Nothing for one without footfalls.
void NoteJumped(World& world, EntityId character, bool jumped);

// Fills the World's FootfallLog. The ticks a client replays after a correction do not run this system, so
// none is noted twice.
class FootfallSystem
{
public:
    void PostFixed(PostFixedContext& ctx);

    // Whole-world overload for tests.
    void Step(World& world, float tickSeconds);

private:
    using FootfallQuery = Query<Read<Footfalls>, Write<FootfallState>, Read<StrideCycle>, Read<SupportState>>;

    void StepImpl(World& world, const StoragePartitionSet* partitions, float tickSeconds);

    CachedQuery<FootfallQuery> Characters;
};
