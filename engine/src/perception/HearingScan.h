#pragma once

#include <ecs/CachedQuery.h>
#include <gameplay_tags/GameplayTagId.h>
#include <perception/HearingSensor.h>
#include <perception/Observation.h>
#include <perception/PerceptionStimuli.h>
#include <spatial/acoustic/AcousticQuery.h>
#include <world/transform/TransformComponents.h>

#include <cstdint>
#include <vector>

class AcousticMaterials;
class PerceptionFrame;
class StoragePartitionSet;
struct HearingStats;

// Every HearingSensor against the stimuli staged since the last scan, in ascending observer order, round and
// through what is in the way. Owner thread, FixedLogic only.
class HearingScan
{
public:
    void Run(World& world, const StoragePartitionSet& partitions, GameplayTagId sense, PerceptionFrame& frame,
             HearingStats& stats);

private:
    struct PlacedEar
    {
        EntityId Entity;
        Vec3d Position;
        float Sensitivity = 1.0f;
        float MetresToLink = 0.0f;
        ScanCoverage Coverage = ScanCoverage::Complete;
    };

    // By where they are in Placed and Stimuli.
    struct HeardStimulus
    {
        std::uint32_t Ear = 0;
        std::uint32_t Stimulus = 0;
        float Confidence = 0.0f;
    };

    void PlaceEars(World& world, const StoragePartitionSet& partitions);
    void HearAll(const World& world, HearingStats& stats);
    void HearOnly(std::uint32_t stimulus);
    // `zones` is null where nothing was baked, and nothing is in the way of anything.
    void HearInReach(std::uint32_t stimulus, const AcousticZones* zones, const AcousticMaterials& materials,
                     HearingStats& stats);
    // Fills InReach with those it could reach if nothing were in the way, and gives the longest reach among them.
    [[nodiscard]] float FindEarsInReach(const PerceptionStimulus& stimulus, const AcousticZones* zones);
    void Report(GameplayTagId sense, PerceptionFrame& frame, HearingStats& stats);

    CachedQuery<Query<Read<WorldTransform>, Read<HearingSensor>>> Ears;
    std::vector<PlacedEar> Placed;
    std::vector<PerceptionStimulus> Stimuli;
    std::vector<std::uint32_t> LoudestFirst;  // of Stimuli
    std::vector<std::uint32_t> InReach;       // of Placed
    std::vector<HeardStimulus> Heard;
    AcousticQuery Acoustics;
};
