#include <physics/SensorOverlaps.h>

SensorOverlaps::SensorOverlaps(std::size_t capacity)
    : Limit(std::max<std::size_t>(capacity, 1))
{
    // Resumed seeds can double what is active, and each active or observed pair publishes at most twice.
    Active.reserve(2 * Limit);
    HeardInside.reserve(2 * Limit);
    Next.reserve(2 * Limit);
    Observed.reserve(Limit);
    Published.reserve(4 * Limit);
}

void SensorOverlaps::Begin()
{
    Queries = {};
    Observed.clear();
    Published.clear();
    HeardInside = Active;
    Overflow = false;
}

bool SensorOverlaps::Observe(SensorPair pair, bool occupied)
{
    if (!pair.Sensor.IsValid() || !pair.Activator.IsValid() || pair.Sensor == pair.Activator)
        return true;
    if (!Observed.empty() && Observed.back().Pair == pair)
    {
        Observed.back().Occupied |= occupied;
        return true;
    }
    if (Observed.size() == Limit)
    {
        if (!Overflow)
            ++Overflows;
        Overflow = true;
        return false;
    }
    Observed.push_back(Observation{ pair, occupied });
    return true;
}

void SensorOverlaps::Await(std::span<const SensorSeed> seeds)
{
    for (const SensorSeed& seed : seeds)
    {
        if (seed.Occupant.IsValid() && std::ranges::find(AwaitedSeeds, seed) != AwaitedSeeds.end())
            continue;
        if (!HasRoomForASeed())
        {
            ++RefusedSeeds;
            continue;
        }
        AwaitedSeeds.push_back(seed);
    }
}

void SensorOverlaps::Seed(SensorPair pair)
{
    InsertSorted(Seeded, pair);
}

void SensorOverlaps::InsertSorted(std::vector<SensorPair>& pairs, SensorPair pair)
{
    const auto at = std::lower_bound(pairs.begin(), pairs.end(), pair);
    if (at == pairs.end() || *at != pair || !pair.Activator.IsValid())
        pairs.insert(at, pair);
}

bool SensorOverlaps::Commit(std::uint64_t tick)
{
    if (Overflow)
        return false;
    std::sort(Observed.begin(), Observed.end(),
        [](const Observation& a, const Observation& b) { return a.Pair < b.Pair; });
    std::size_t unique = 0;
    for (const Observation& observation : Observed)
    {
        if (unique != 0 && Observed[unique - 1].Pair == observation.Pair)
            Observed[unique - 1].Occupied |= observation.Occupied;
        else
            Observed[unique++] = observation;
    }
    Observed.resize(unique);
    Next.clear();
    std::size_t previous = 0;
    for (const Observation& observation : Observed)
    {
        while (previous < Active.size() && Active[previous] < observation.Pair)
            Published.push_back({ Active[previous++], SensorTransition::Exit, tick });
        const bool wasInside = previous < Active.size() && Active[previous] == observation.Pair;
        if (wasInside)
            ++previous;
        if (observation.Occupied)
        {
            Next.push_back(observation.Pair);
            Published.push_back({ observation.Pair, wasInside ? SensorTransition::Stay : SensorTransition::Enter, tick });
        }
        else
        {
            if (!wasInside)
                Published.push_back({ observation.Pair, SensorTransition::Enter, tick });
            Published.push_back({ observation.Pair, SensorTransition::Exit, tick });
        }
    }
    while (previous < Active.size())
        Published.push_back({ Active[previous++], SensorTransition::Exit, tick });
    Active.swap(Next);
    return true;
}
