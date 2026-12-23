#pragma once

#include <ecs/EntityId.h>
#include <logic/decision/DecisionAgentSystem.h>
#include <logic/selection/SelectionEvaluator.h>
#include <spatial/candidates/CandidateTrace.h>

#include <optional>
#include <span>
#include <string>

struct BoundDecisionProfile;
class World;

// The last decision an agent made, for describing and drawing it.
struct DecisionRecord
{
    EntityId Agent{};
    const BoundDecisionProfile* Profile = nullptr;
    SelectionTrace Trace{};
    std::string Note{};
    // The last start the ability system turned away, kept past the decisions after it.
    std::string Refused{};
    std::optional<CandidateTrace> Places{};
    // The last place run that found nowhere, kept past the runs after it.
    std::optional<CandidateTrace> LastFailedPlaces{};
};

[[nodiscard]] std::string DescribeDecision(const DecisionRecord& record);

// Lines from each agent to where it goes, its target, and the places `records` weighed. Clears the channel when
// the settings do not draw.
void DrawDecisions(World& world, const DecisionRunSettings& settings, std::span<const DecisionRecord> records);
