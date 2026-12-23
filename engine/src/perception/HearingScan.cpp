#include "HearingScan.h"

#include <perception/PerceptionFrame.h>
#include <perception/PerceptionSystem.h>
#include <spatial/acoustic/AcousticMaterials.h>
#include <spatial/acoustic/ZoneAcoustics.h>
#include <world/SimulationAuthority.h>

#include <algorithm>
#include <functional>
#include <limits>
#include <numeric>
#include <utility>

bool StagePerceptionStimulus(World& world, const PerceptionStimulus& stimulus)
{
    if (!IsSimulationAuthority(world) || !(stimulus.Radius >= 0.0f))
        return false;
    if (!world.HasResource<PerceptionStimuli>())
        world.AddResource<PerceptionStimuli>();
    world.GetResource<PerceptionStimuli>().Staged.push_back(stimulus);
    return true;
}

void HearingScan::Run(World& world, const StoragePartitionSet& partitions, GameplayTagId sense, PerceptionFrame& frame,
                      HearingStats& stats)
{
    Stimuli.clear();
    if (PerceptionStimuli* stimuli = world.TryGetResource<PerceptionStimuli>())
        std::swap(Stimuli, stimuli->Staged);
    stats.Stimuli = static_cast<std::uint32_t>(Stimuli.size());
    if (!world.IsRegistered<HearingSensor>())
        return;

    PlaceEars(world, partitions);
    stats.Sensors = static_cast<std::uint32_t>(Placed.size());
    HearAll(world, stats);
    Report(sense, frame, stats);
}

void HearingScan::PlaceEars(World& world, const StoragePartitionSet& partitions)
{
    Placed.clear();
    Ears.In(world).ForEachChunkIn(partitions, [this](auto& view) {
        const auto transforms = view.template Read<WorldTransform>();
        const auto ears = view.template Read<HearingSensor>();
        for (std::uint32_t row = 0; row < view.Count(); ++row)
            Placed.push_back({ .Entity = view.Entity(row),
                               .Position = EarPosition(ears[row], transforms[row].Value),
                               .Sensitivity = ears[row].Sensitivity });
    });
    std::ranges::sort(Placed, {}, &PlacedEar::Entity);
}

void HearingScan::HearAll(const World& world, HearingStats& stats)
{
    Heard.clear();
    if (Stimuli.empty() || Placed.empty())
        return;
    const AcousticZones* zones = world.TryGetResource<AcousticZones>();
    if (zones != nullptr && zones->Count() == 0)
        zones = nullptr;
    for (PlacedEar& ear : Placed)
        ear.MetresToLink = zones != nullptr ? zones->MetresToLink(ear.Position) : std::numeric_limits<float>::infinity();

    LoudestFirst.resize(Stimuli.size());
    std::iota(LoudestFirst.begin(), LoudestFirst.end(), 0u);
    std::ranges::stable_sort(LoudestFirst, std::ranges::greater{},
                             [this](std::uint32_t stimulus) { return Stimuli[stimulus].Radius; });
    for (const std::uint32_t stimulus : LoudestFirst)
        if (Stimuli[stimulus].Only.IsValid())
            HearOnly(stimulus);
        else
            HearInReach(stimulus, zones, AcousticMaterialsOf(world), stats);
    std::ranges::sort(Heard, {}, [](const HeardStimulus& heard) { return std::pair(heard.Ear, heard.Stimulus); });
}

void HearingScan::HearOnly(std::uint32_t stimulus)
{
    const EntityId only = Stimuli[stimulus].Only;
    const auto ear = std::ranges::lower_bound(Placed, only, {}, &PlacedEar::Entity);
    if (ear != Placed.end() && ear->Entity == only && Stimuli[stimulus].Source != only)
        Heard.push_back({ .Ear = static_cast<std::uint32_t>(ear - Placed.begin()), .Stimulus = stimulus, .Confidence = 1.0f });
}

void HearingScan::HearInReach(std::uint32_t stimulus, const AcousticZones* zones, const AcousticMaterials& materials,
                              HearingStats& stats)
{
    const PerceptionStimulus& made = Stimuli[stimulus];
    const float longestReach = FindEarsInReach(made, zones);
    if (InReach.empty())
        return;
    const bool walks = zones != nullptr && stats.Walks < HearingStats::kMostWalks
                    && stats.Questions < HearingStats::kMostQuestions;
    if (walks)
    {
        ++stats.Walks;
        Acoustics.StandAt(*zones, made.Position, longestReach + AcousticWalk::kStride);
    }
    for (const std::uint32_t place : InReach)
    {
        PlacedEar& ear = Placed[place];
        const bool asks = walks && stats.Questions < HearingStats::kMostQuestions;
        if (asks)
            ++stats.Questions;
        else if (zones != nullptr)
        {
            ++stats.Unasked;
            ear.Coverage = ScanCoverage::Partial;
        }
        const float reach = made.Radius * ear.Sensitivity;
        const float metres = asks ? SeemsAsFarAs(Acoustics.Ask(ear.Position, materials))
                                  : Vec3d::Distance(made.Position, ear.Position);
        if (metres <= reach)
            Heard.push_back({ .Ear = place, .Stimulus = stimulus, .Confidence = reach > 0.0f ? 1.0f - metres / reach : 1.0f });
    }
}

float HearingScan::FindEarsInReach(const PerceptionStimulus& stimulus, const AcousticZones* zones)
{
    InReach.clear();
    float longestReach = 0.0f;
    const float toLink = zones != nullptr ? zones->MetresToLink(stimulus.Position) : std::numeric_limits<float>::infinity();
    for (std::uint32_t place = 0; place < Placed.size(); ++place)
    {
        const PlacedEar& ear = Placed[place];
        const float least = std::min(Vec3d::Distance(stimulus.Position, ear.Position), toLink + ear.MetresToLink);
        const float reach = stimulus.Radius * ear.Sensitivity;
        if (stimulus.Source == ear.Entity || least > reach)
            continue;
        InReach.push_back(place);
        longestReach = std::max(longestReach, reach);
    }
    return longestReach;
}

void HearingScan::Report(GameplayTagId sense, PerceptionFrame& frame, HearingStats& stats)
{
    auto heard = Heard.begin();
    for (std::uint32_t place = 0; place < Placed.size(); ++place)
    {
        frame.BeginScan(Placed[place].Entity, sense);
        for (; heard != Heard.end() && heard->Ear == place; ++heard)
        {
            const PerceptionStimulus& stimulus = Stimuli[heard->Stimulus];
            frame.Add(stimulus.Source, stimulus.Position, heard->Confidence, stimulus.Kind);
        }
        frame.EndScan(Placed[place].Coverage);
        stats.PartialScans += Placed[place].Coverage == ScanCoverage::Partial ? 1u : 0u;
    }
    stats.Heard = static_cast<std::uint32_t>(Heard.size());
}
