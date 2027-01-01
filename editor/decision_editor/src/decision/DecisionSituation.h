#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>

// What became of the ability of the tactic an agent runs.
enum class RunningAbility : std::uint8_t
{
    Lives,
    JustEnded,
};

// The moment an author asks "what would it do here?" about. Names rather than indices, so it stands while the profile
// it is asked of is edited.
struct DecisionSituation
{
    // Empty for the state it starts in.
    std::string State;
    float StateSeconds = 10.0f;

    // By the name its state gives it; empty for none.
    std::string Running;
    float RunningSeconds = 5.0f;
    RunningAbility Ability = RunningAbility::Lives;

    // What each question comes to, by its words; no value is no answer.
    std::map<std::string, std::optional<double>> Answers;
    // Claims that others hold every place of, by tag.
    std::set<std::string> FullClaims;
    // Tactics that find nowhere to go, by the first qualified name that does the same.
    std::set<std::string> NowhereToGo;
    // Which of the draws a state that picks near the best makes.
    std::uint64_t Draw = 0;
};
