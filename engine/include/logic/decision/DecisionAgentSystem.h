#pragma once

#include <assets/data/DataAssetLease.h>
#include <ecs/EntityId.h>
#include <ecs/Query.h>
#include <gameplay_tags/GameplayTagId.h>
#include <logic/decision/DecisionAgent.h>
#include <logic/decision/DecisionProfile.h>
#include <logic/selection/SelectionEvaluator.h>
#include <logic/selection/SelectionTable.h>
#include <math/Vec.h>
#include <perception/ObservationMemory.h>
#include <spatial/candidates/CandidateTrace.h>
#include <spatial/candidates/CandidateTypes.h>
#include <world/transform/TransformComponents.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

class AuthoredQueryDispatcher;
class CandidateEvaluator;
class RuntimeWorld;
class Logger;
class World;
struct FixedLogicContext;
struct RuntimeAssets;

enum class DecisionTurn : std::uint8_t
{
    // Its clocks run and it decides when they say so.
    Decide,
    // Its clocks run, and a decision that falls due waits for the hold to end.
    Hold,
    // Left alone entirely this tick: it is leaving.
    Skip,
};

struct DecisionPlace
{
    Vec3d Position = Vec3d::Zero();
    float Score = 0.0f;
};

// An option as the game's hooks hear of it, for as long as the hook runs.
struct DecisionOption
{
    std::string_view Name;
    // The gameplay tags its tactic, or its plan, carries.
    std::span<const GameplayTagId> Tags;
};

// What the game adds to a decision. Each is optional.
struct DecisionHooks
{
    // The profile the agent decides by, unchanged where it is until the pass ends; null leaves the agent alone.
    std::function<const DecisionProfile*(const World&, EntityId)> ProfileOf{};
    // A profile's table or tactics bound, or bound again: what the game prepares per profile.
    std::function<void(const DecisionProfile&)> Bound{};
    // Every tick before its clocks run: the game's own clocks, and whether it decides.
    std::function<DecisionTurn(World&, EntityId, float elapsed)> Turn{};
    // It has a target again after having none.
    std::function<void(World&, EntityId)> TargetFound{};
    // Once the target is known, before anything is measured.
    std::function<void(World&, EntityId, DecisionAgent&, const ObservationMemoryEntry* target, const Vec3d& position)>
        Prepare{};
    // The ability of the option it was running has ended.
    std::function<void(World&, EntityId, const DecisionOption& option)> OptionEnded{};
    // It chose an option, or chose a new place for the one it holds. An option refused its first start never
    // ends: another choice follows, or Stopped.
    std::function<void(World&, EntityId, const DecisionOption& option, bool changed)> OptionChosen{};
    // Nothing qualified, so it stopped.
    std::function<void(World&, EntityId)> Stopped{};
};

// What the passes have done since the agents were made, counted so a test can bound the work without a clock.
struct DecisionRunStats
{
    std::uint64_t Ticks = 0;
    std::uint64_t Decisions = 0;
    // Decisions that found the tick's place work spent, and so joined the wait for a place run.
    std::uint64_t PlaceWaits = 0;
    // Agents waiting for a place run when the last pass ended.
    std::uint32_t Waiting = 0;
    // Walks of the World for a group's members.
    std::uint64_t GroupCounts = 0;
    double Seconds = 0.0;
    double WorstSeconds = 0.0;
};

struct DecisionRunSettings
{
    bool Frozen = false;
    bool Drawing = false;
    // Place runs start in a tick until those before have weighed this many (CandidateRunResult::Weighed), so a
    // tick goes over by at most its last run.
    std::uint32_t PlaceWork = 1800;
    std::string_view DebugChannel = "decision";
};

// Decides for every DecisionAgent on its own clock, on the authority: a target
// from memory, an option from the profile's tactics or table, a place for it, and
// its ability requested by name. The game owns the system that calls Run, and
// supplies hooks for what it adds; its rules and places read authored queries. docs/gameplay/decision-agent.md.
class DecisionAgents
{
public:
    struct Services
    {
        RuntimeAssets* Assets = nullptr;
        const AuthoredQueryDispatcher* Queries = nullptr;
        // Where an agent stands on navigation, for its place evaluations.
        const RuntimeWorld* Runtime = nullptr;
        // Runs place evaluations; without one every option that needs a place is unavailable.
        std::function<CandidateEvaluator*()> Candidates{};
        Logger* Log = nullptr;
    };

    DecisionAgents(Services services, DecisionHooks hooks);
    ~DecisionAgents();
    DecisionAgents(const DecisionAgents&) = delete;
    DecisionAgents& operator=(const DecisionAgents&) = delete;

    void Run(FixedLogicContext& ctx, const DecisionRunSettings& settings);
    // Releases every asset lease; decisions resume once the next tick binds again.
    void Close();

    // Whether a decision has bound the profile yet.
    [[nodiscard]] bool HasBound(const DecisionProfile& profile) const;
    // An option by its index, binding the profile first if no decision has;
    // nameless when it does not bind or has no such option.
    [[nodiscard]] DecisionOption OptionAt(const World& world, const DecisionProfile& profile, std::uint32_t option);
    // The group an agent decides with: its ObservationSharing group.
    [[nodiscard]] static GameplayTagId GroupOf(const World& world, EntityId agent);
    // The group's members in identity order as this pass found them, walking the
    // World only the first time a pass asks; valid until the next pass begins.
    [[nodiscard]] std::span<const EntityId> GroupMembers(const World& world, GameplayTagId group);

    [[nodiscard]] std::string Describe(EntityId agent) const;
    [[nodiscard]] DecisionRunStats Stats() const;
    [[nodiscard]] std::string DescribeCost() const;

private:
    struct State;
    std::unique_ptr<State> Impl;
};

// Lets go of what `agent` held in the world it was in -- its claim, its target, where its option sent it,
// what it last knew of a contact -- so it chooses again from nothing, as after a relocation.
void ForgetDecisionPlace(World& world, EntityId agent);
