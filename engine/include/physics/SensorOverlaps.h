#pragma once

#include <core/identity/Id.h>
#include <ecs/EntityId.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

struct SensorQueryCounts
{
    std::uint64_t Overlaps = 0;
    std::uint64_t Casts = 0;
};

struct SensorPair
{
    EntityId Sensor;
    EntityId Activator;
    auto operator<=>(const SensorPair&) const = default;
};

// A pair a load says was occupied, by the persistent ids of its two ends. An occupant with no id
// will not be back.
struct SensorSeed
{
    PersistentEntityId Sensor;
    PersistentEntityId Occupant;
    friend bool operator==(const SensorSeed&, const SensorSeed&) = default;
};

enum class SensorTransition : std::uint8_t { Enter, Stay, Exit };

struct SensorOccurrence
{
    SensorPair Pair;
    SensorTransition Transition;
    std::uint64_t Tick = 0;
};

// Owner-thread observations; Commit publishes one complete, sorted physics sample.
class SensorOverlaps
{
public:
    explicit SensorOverlaps(std::size_t capacity = 4096);

    void Begin();
    void RecordQueries(bool cast) { ++Queries.Overlaps; Queries.Casts += cast ? 1 : 0; }
    [[nodiscard]] SensorQueryCounts QueryCounts() const { return Queries; }
    [[nodiscard]] bool Observe(SensorPair pair, bool occupied);
    [[nodiscard]] bool Commit(std::uint64_t tick);

    template<class Predicate>
    void ForgetIf(Predicate&& predicate)
    {
        ForgetPairsIf(predicate);
        std::erase_if(Seeded, predicate);
    }

    // For what was seen of entities this sample does not cover.
    template<class Predicate>
    void DiscardObservationsIf(Predicate&& predicate)
    {
        std::erase_if(Observed, [&](const Observation& observation) { return predicate(observation.Pair); });
    }

    // The pairs fixed logic takes to be inside. It hears the published sample on the next tick.
    [[nodiscard]] std::span<const SensorPair> Heard() const { return HeardInside; }

    // Forgets the pairs, but keeps each heard one as a seed. A seed past the capacity is refused and counted.
    template<class Predicate>
    void SuspendIf(Predicate&& predicate)
    {
        for (const SensorPair& pair : HeardInside)
        {
            if (!predicate(pair))
                continue;
            if (HasRoomForASeed())
                Seed(pair);
            else
                ++RefusedSeeds;
        }
        ForgetPairsIf(predicate);
    }

    // Seeds wait here until both ends are alive; past the capacity they are refused and counted.
    void Await(std::span<const SensorSeed> seeds);
    [[nodiscard]] std::span<const SensorSeed> Awaited() const { return AwaitedSeeds; }
    template<class Predicate>
    void ForgetAwaitedIf(Predicate&& predicate)
    {
        std::erase_if(AwaitedSeeds, predicate);
    }
    [[nodiscard]] std::uint64_t RefusedSeedCount() const { return RefusedSeeds; }

    // A pair last heard to be inside, waiting for a sample that can tell whether it still is. An
    // invalid activator stands for an occupant that will not be back.
    void Seed(SensorPair pair);
    [[nodiscard]] std::span<const SensorPair> Seeds() const { return Seeded; }
    // Before Commit, for the seeds whose pair this sample covers: it publishes Stay or Exit for each.
    // An overflowed sample publishes nothing, so it resumes none.
    template<class Predicate>
    void ResumeIf(Predicate&& predicate)
    {
        if (Overflow)
            return;
        std::erase_if(Seeded, [&](const SensorPair& pair) {
            if (!predicate(pair))
                return false;
            InsertSorted(Active, pair);
            InsertSorted(HeardInside, pair);
            return true;
        });
    }

    [[nodiscard]] std::span<const SensorOccurrence> Occurrences() const { return Published; }
    [[nodiscard]] std::span<const SensorPair> Pairs() const { return Active; }
    [[nodiscard]] std::size_t Capacity() const { return Limit; }
    [[nodiscard]] std::uint64_t OverflowCount() const { return Overflows; }

private:
    struct Observation
    {
        SensorPair Pair;
        bool Occupied;
    };

    // Leaves the seeds, which wait for a sample that can see their pair.
    template<class Predicate>
    void ForgetPairsIf(Predicate&& predicate)
    {
        std::erase_if(Active, predicate);
        std::erase_if(HeardInside, predicate);
        DiscardObservationsIf(predicate);
        std::erase_if(Published, [&](const SensorOccurrence& occurrence) { return predicate(occurrence.Pair); });
    }

    // Keeps equal pairs with an invalid activator: each is a different occupant that will not be back.
    static void InsertSorted(std::vector<SensorPair>& pairs, SensorPair pair);
    [[nodiscard]] bool HasRoomForASeed() const { return AwaitedSeeds.size() + Seeded.size() < Limit; }

    SensorQueryCounts Queries;
    std::size_t Limit;
    std::vector<SensorPair> Active;
    std::vector<SensorPair> HeardInside;
    std::vector<SensorPair> Next;
    std::vector<Observation> Observed;
    std::vector<SensorOccurrence> Published;
    std::vector<SensorSeed> AwaitedSeeds;
    std::vector<SensorPair> Seeded;
    std::uint64_t Overflows = 0;
    std::uint64_t RefusedSeeds = 0;
    bool Overflow = false;
};
