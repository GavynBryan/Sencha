#pragma once

#include "decision/DecisionSituation.h"
#include "decision/HandSetAnswers.h"

#include <authored/AuthoredApi.h>
#include <core/metadata/DataSchema.h>
#include <ecs/World.h>
#include <logic/decision/DecisionTransition.h>
#include <logic/decision/DecisionVocabulary.h>
#include <logic/decision/TacticTable.h>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

class ProjectVocabulary;
struct RuntimeAssets;

enum class TrialAnswerSource : std::uint8_t
{
    Situation,
    // How long ago a tactic with the tag ended, which one that runs changes.
    TacticClock,
    // What the agent runs and the state it is in say already.
    Agent,
};

// Something the profile asks, once however many of its rules do.
struct TrialQuestion
{
    // "how far its target is".
    std::string Words;
    DataFieldKind Kind = DataFieldKind::Float;
    std::string Units;
    DataNumericConstraints Limits;
    TrialAnswerSource Source = TrialAnswerSource::Situation;
    // TacticClock only.
    GameplayTagId Tag{};
};

// What the situation has it answered with, or what it is taken to be until somebody says: no, nought, and for a clock
// that no such tactic has run. None is no answer.
[[nodiscard]] std::optional<double> AnswerIn(const DecisionSituation& situation, const TrialQuestion& question);

// Why a tactic could not be chosen, whatever it needs.
enum class TacticBar : std::uint8_t
{
    None,
    ClaimFull,
    // It claims a tag the project does not declare, and so never runs.
    ClaimUnknown,
    // The step before chose it, and it found no place.
    NowhereToGo,
};

// One decision. A trial takes more than one when what it chose found nowhere to go.
struct TrialStep
{
    // The state whose exits were looked at, and what became of each.
    std::uint32_t From = 0;
    std::vector<DecisionExitOutcome> Exits;
    // The state it chose in.
    std::uint32_t State = 0;
    // For each tactic of the profile.
    std::vector<TacticBar> Bars;
    SelectionTrace Trace;
    DecisionOutcome Outcome;
    // The tactic it comes to run; none when nothing can.
    std::optional<std::uint32_t> Does;
    // It goes on with what it was running.
    bool GoesOn = false;
    bool NowhereToGo = false;
};

// Decides as an agent of the profile would in a situation set by hand, by the game's own tactics, exits and scoring
// (docs/gameplay/decision-agent.md, "The situation lab"). Its agent is granted every ability its tactics run.
class DecisionTrial
{
public:
    DecisionTrial(RuntimeAssets& assets, ProjectVocabulary& vocabulary);

    // Binds again when the profile, a tactic it uses or a name it asks by has changed.
    void Update(const DecisionProfile& profile);
    void Clear();

    [[nodiscard]] bool IsBound() const { return ByHand != nullptr; }
    // Why it is not bound.
    [[nodiscard]] const std::string& Problem() const { return Problem_; }

    // What the author should know though its agents can decide, such as a state nothing leads to.
    [[nodiscard]] const std::vector<std::string>& Advice() const { return Advice_; }

    // The rest only while it is bound.
    [[nodiscard]] const SelectionTable& Table() const { return *Tactics->Table(); }
    [[nodiscard]] const DecisionStateGraph& Graph() const { return Graph_; }
    [[nodiscard]] const DecisionAction& ActionOf(std::uint32_t option) const { return Tactics->ActionOf(option); }
    [[nodiscard]] const std::string& TacticName(std::uint32_t option) const { return Graph_.Tactics[option].Name; }
    [[nodiscard]] const std::string& StateName(std::uint32_t state) const { return Graph_.States[state].Name; }
    // In the table's question order.
    [[nodiscard]] std::span<const TrialQuestion> Questions() const { return Questions_; }
    // The first tactic that does exactly what `option` does, which stands for all that do.
    [[nodiscard]] const std::string& PlaceName(std::uint32_t option) const;
    [[nodiscard]] std::uint32_t StateOf(const DecisionSituation& situation) const;
    // The tactic it runs, when its state lists that.
    [[nodiscard]] std::optional<std::uint32_t> RunningIn(const DecisionSituation& situation) const;

    [[nodiscard]] std::vector<TrialStep> Decide(const DecisionSituation& situation);

private:
    void ReleaseQuestions();
    void BindQuestions();
    [[nodiscard]] TrialQuestion Describe(const SelectionQuestion& question) const;
    [[nodiscard]] const GameplayTagRegistry* Tags() const;
    void GiveAnswers(const DecisionSituation& situation);
    [[nodiscard]] DecisionAgent AgentIn(const DecisionSituation& situation) const;
    [[nodiscard]] std::vector<TacticBar> BarsIn(const DecisionSituation& situation) const;
    [[nodiscard]] TrialStep DecideOnce(const DecisionSituation& situation, DecisionAgent& agent, DecisionProgress progress,
                                       std::vector<TacticBar> bars);

    RuntimeAssets& Assets;
    ProjectVocabulary& Vocabulary;
    std::uint64_t NamesBound = 0;
    DecisionProfile Profile;
    std::optional<TacticTable> Tactics;
    DecisionStateGraph Graph_;
    std::vector<TrialQuestion> Questions_;
    std::string Problem_;
    std::vector<std::string> Advice_;

    // Holds the agent, for the questions that are about it.
    World Scene;
    std::array<EntityId, 2> Entities{};
    DecisionQueries OfAgent{ Scene };
    std::unique_ptr<AuthoredQueryDispatcher> AgentQueries;
    AuthoredApiBindings OfAgentBound;
    std::unique_ptr<HandSetAnswers> ByHand;
    SelectionScratch Scratch;
};
