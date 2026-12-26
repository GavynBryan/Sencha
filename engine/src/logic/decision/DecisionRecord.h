#pragma once

#include <ecs/EntityId.h>
#include <logic/decision/DecisionAgentSystem.h>
#include <logic/decision/DecisionTransition.h>
#include <logic/selection/SelectionRun.h>
#include <spatial/candidates/CandidateTrace.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

struct BoundDecisionProfile;
class World;

// The last decision an agent made, for describing and drawing it.
struct DecisionRecord
{
    EntityId Agent{};
    const BoundDecisionProfile* Profile = nullptr;
    // The bind of the profile that the indices here and the trace are of.
    std::uint32_t Revision = 0;
    SelectionTrace Trace{};
    std::uint32_t State = kNoDecisionState;
    // What took it to its state.
    std::string Entered{};
    // The state whose exits were looked at, which one of them may have left, and what became of each.
    std::uint32_t WeighedIn = kNoDecisionState;
    std::vector<DecisionExitOutcome> Exits{};
    std::string Note{};
    // The last start the ability system turned away, kept past the decisions after it.
    std::string Refused{};
    std::optional<CandidateTrace> Places{};
    // The last place run that found nowhere, kept past the runs after it.
    std::optional<CandidateTrace> LastFailedPlaces{};
};

// "from 'idle': decision.has_target = 1.000", for the exit just taken.
[[nodiscard]] std::string DescribeExitTaken(const DecisionRecord& record, std::uint32_t exit);
[[nodiscard]] std::string DescribeDecision(const DecisionRecord& record);

// Lines from each agent to where it goes, its target, and the places `records` weighed. Clears the channel when
// the settings do not draw.
void DrawDecisions(World& world, const DecisionRunSettings& settings, std::span<const DecisionRecord> records);
