#include "decision/DecisionTrial.h"

#include "decision/QuestionWords.h"
#include "vocabulary/ProjectVocabulary.h"

#include <core/text/JoinText.h>
#include <gameplay_tags/GameplayTagRegistry.h>

#include <algorithm>
#include <utility>

namespace
{
using QueriesOfAgent = AuthoredApiDefinition<DecisionQueries>;

[[nodiscard]] TrialAnswerSource SourceOf(const SelectionQuestion& question)
{
    const bool aboutAgent = question.Entities.size() == 1 && question.Entities.front() == 0;
    if (aboutAgent && question.Query == QueriesOfAgent::Name_SecondsSinceTactic)
        return TrialAnswerSource::TacticClock;
    const bool agentSays = question.Query == QueriesOfAgent::Name_StateSeconds || question.Query == QueriesOfAgent::Name_OptionSeconds
                        || question.Query == QueriesOfAgent::Name_RunningTactic;
    return aboutAgent && agentSays ? TrialAnswerSource::Agent : TrialAnswerSource::Situation;
}

[[nodiscard]] GameplayTagId TagAskedAbout(const SelectionQuestion& question)
{
    GameplayTagId tag;
    for (const AuthoredValue& argument : question.Call.Arguments.Values())
        if (argument.TryGetTag(tag))
            break;
    return tag;
}

[[nodiscard]] std::vector<GameplayTagId> TagsOf(const DecisionAction& action, const GameplayTagRegistry* tags)
{
    std::vector<GameplayTagId> found;
    for (const std::string& tag : action.Tags)
        if (const GameplayTagId id = tags != nullptr ? tags->FindTag(tag) : GameplayTagId{}; id.IsValid())
            found.push_back(id);
    return found;
}

[[nodiscard]] std::uint64_t RuledOutBy(std::span<const TacticBar> bars)
{
    std::uint64_t ruledOut = 0;
    for (std::uint32_t option = 0; option < bars.size(); ++option)
        if (bars[option] != TacticBar::None)
            ruledOut |= SelectionOptionBit(option);
    return ruledOut;
}
} // namespace

std::optional<double> AnswerIn(const DecisionSituation& situation, const TrialQuestion& question)
{
    const auto found = situation.Answers.find(question.Words);
    if (found != situation.Answers.end())
        return found->second;
    return question.Source == TrialAnswerSource::TacticClock ? static_cast<double>(kNeverSeconds)
                                                             : std::max(question.Limits.Minimum.value_or(0.0), 0.0);
}

DecisionTrial::DecisionTrial(RuntimeAssets& assets, ProjectVocabulary& vocabulary)
    : Assets(assets)
    , Vocabulary(vocabulary)
{
    Scene.RegisterComponent<DecisionAgent>();
    static_assert(std::tuple_size_v<decltype(Entities)> == std::tuple_size_v<std::remove_cvref_t<decltype(kDecisionEntities)>>);
    for (EntityId& entity : Entities)
        entity = Scene.CreateEntity();
    Scene.AddComponent(Entities.front(), DecisionAgent{});
}

const GameplayTagRegistry* DecisionTrial::Tags() const
{
    return Vocabulary.Names().Names().TryGetResource<GameplayTagRegistry>();
}

void DecisionTrial::ReleaseQuestions()
{
    ByHand.reset();
    OfAgentBound.Reset();
    AgentQueries.reset();
    Questions_.clear();
}

void DecisionTrial::Clear()
{
    ReleaseQuestions();
    Tactics.reset();
    Problem_.clear();
}

void DecisionTrial::Update(const DecisionProfile& profile)
{
    if (!Tactics || NamesBound != Vocabulary.Revision() || Profile != profile)
    {
        Clear();
        Profile = profile;
        NamesBound = Vocabulary.Revision();
        Tactics.emplace(Profile);
    }
    std::vector<std::string> errors;
    if (Tactics->Update(Assets, &Vocabulary.Names().Queries(), Tags(), errors) != LeasedBindingStep::Rebound)
        return;
    ReleaseQuestions();
    Problem_ = JoinText(errors, "; ");
    if (Tactics->Table() != nullptr)
        BindQuestions();
}

void DecisionTrial::BindQuestions()
{
    Graph_ = Tactics->StateGraph();
    FindStateTimeQuestions(Graph_, Table());
    AgentQueries = std::make_unique<AuthoredQueryDispatcher>(Vocabulary.Names().Queries());
    OfAgentBound = BindAuthoredApi(nullptr, AgentQueries.get(), OfAgent);
    ByHand = std::make_unique<HandSetAnswers>(*AgentQueries, Table(), Entities);
    for (std::uint32_t index = 0; index < Table().Questions().size(); ++index)
    {
        Questions_.push_back(Describe(Table().Questions()[index]));
        if (Questions_.back().Source == TrialAnswerSource::Situation)
            ByHand->Take(index);
    }
}

TrialQuestion DecisionTrial::Describe(const SelectionQuestion& question) const
{
    const VocabularyCatalog& names = Vocabulary.Names();
    const DataFieldSchema& result = names.Queries().Get(question.Call.Query.Slot)->Result;
    return { .Words = WordsForQuestion(names.Declared(), Tags(), question),
             .Kind = result.Kind,
             .Units = result.Units,
             .Limits = result.Numeric,
             .Source = SourceOf(question),
             .Tag = TagAskedAbout(question) };
}

std::vector<std::string> DecisionTrial::Advice() const
{
    return FindDecisionStateProblems(Graph_, Table(), &Vocabulary.Names().Queries(), Profile.DecisionSeconds);
}

const std::string& DecisionTrial::PlaceName(std::uint32_t option) const
{
    std::uint32_t first = 0;
    while (ActionOf(first) != ActionOf(option))
        ++first;
    return Graph_.TacticNames[first];
}

std::uint32_t DecisionTrial::StateOf(const DecisionSituation& situation) const
{
    const auto named = std::ranges::find(Graph_.States, situation.State, &BoundDecisionState::Name);
    return named != Graph_.States.end() ? static_cast<std::uint32_t>(named - Graph_.States.begin()) : Graph_.Start;
}

std::optional<std::uint32_t> DecisionTrial::RunningIn(const DecisionSituation& situation) const
{
    const SelectionGroup& tactics = Graph_.States[StateOf(situation)].Tactics;
    for (std::uint32_t option = tactics.First; tactics.Contains(option); ++option)
        if (Graph_.Tactics[option].Name == situation.Running)
            return option;
    return std::nullopt;
}

DecisionAgent DecisionTrial::AgentIn(const DecisionSituation& situation) const
{
    DecisionAgent agent;
    agent.State = StateOf(situation);
    agent.StateSeconds = situation.StateSeconds;
    std::size_t clocks = 0;
    for (const TrialQuestion& question : Questions_)
        if (question.Source == TrialAnswerSource::TacticClock && clocks < kMostTacticTags)
            agent.SinceTactics.Clocks[clocks++] = {
                .Tag = question.Tag, .SinceEnded = static_cast<float>(AnswerIn(situation, question).value_or(kNeverSeconds)) };
    if (const std::optional<std::uint32_t> running = RunningIn(situation))
    {
        agent.Option = *running;
        agent.OptionSeconds = situation.RunningSeconds;
        agent.SinceTactics.Begin(TagsOf(ActionOf(*running), Tags()));
    }
    return agent;
}

void DecisionTrial::GiveAnswers(const DecisionSituation& situation)
{
    for (std::uint32_t index = 0; index < Questions_.size(); ++index)
        if (Questions_[index].Source == TrialAnswerSource::Situation)
            ByHand->Set(index, AnswerIn(situation, Questions_[index]));
}

std::vector<TacticBar> DecisionTrial::BarsIn(const DecisionSituation& situation) const
{
    const std::optional<std::uint32_t> running = RunningIn(situation);
    const std::string held = running && situation.Ability == RunningAbility::Lives ? ActionOf(*running).Claim.Tag : std::string();
    std::vector<TacticBar> bars(Graph_.Tactics.size(), TacticBar::None);
    for (std::uint32_t option = 0; option < bars.size(); ++option)
    {
        const std::string& claim = ActionOf(option).Claim.Tag;
        if (claim.empty())
            continue;
        if (const GameplayTagRegistry* tags = Tags(); tags == nullptr || !tags->FindTag(claim).IsValid())
            bars[option] = TacticBar::ClaimUnknown;
        else if (situation.FullClaims.contains(claim) && claim != held)
            bars[option] = TacticBar::ClaimFull;
    }
    return bars;
}

TrialStep DecisionTrial::DecideOnce(const DecisionSituation& situation, DecisionAgent& agent, DecisionProgress progress,
                                    std::vector<TacticBar> bars)
{
    const std::optional<std::uint32_t> current = agent.Option != kNoDecisionOption ? std::optional(agent.Option) : std::nullopt;
    const DecisionAction* running = current ? &ActionOf(*current) : nullptr;
    progress.Committed = HoldsWhileItLives(Graph_, agent, running);
    TrialStep step;
    step.From = agent.State;
    step.Bars = std::move(bars);
    SelectionRun run(ByHand->Queries(), Table(),
                     SelectionRunInput{ .Entities = Entities, .Current = current, .CurrentSeconds = agent.OptionSeconds,
                                        .Unavailable = RuledOutBy(step.Bars), .Seed = situation.Draw },
                     Scratch, &step.Trace);
    step.Outcome = ChooseTactic(Graph_, agent, progress, run, step.Exits);
    step.State = agent.State;
    if (step.Outcome.Held)
        step.Does = current;
    else if (step.Outcome.Choice.Status == SelectionStatus::Success)
        step.Does = step.Outcome.Choice.Option;
    if (!step.Does)
        return step;
    const DecisionAction& action = ActionOf(*step.Does);
    step.GoesOn = GoesOn(Graph_.States[step.State], { agent.Option, running }, { *step.Does, &action });
    step.NowhereToGo = !step.GoesOn && !action.Position.empty() && situation.NowhereToGo.contains(PlaceName(*step.Does));
    return step;
}

std::vector<TrialStep> DecisionTrial::Decide(const DecisionSituation& situation)
{
    GiveAnswers(situation);
    DecisionAgent& agent = *Scene.TryGet<DecisionAgent>(Entities.front());
    agent = AgentIn(situation);
    DecisionProgress progress;
    if (agent.Option != kNoDecisionOption && situation.Ability == RunningAbility::JustEnded)
    {
        progress.Ended = agent.Option;
        agent.Option = kNoDecisionOption;
        agent.SinceTactics.End();
    }
    std::vector<TrialStep> steps{ DecideOnce(situation, agent, progress, BarsIn(situation)) };
    while (steps.back().NowhereToGo)
    {
        std::vector<TacticBar> bars = steps.back().Bars;
        bars[*steps.back().Does] = TacticBar::NowhereToGo;
        steps.push_back(DecideOnce(situation, agent, {}, std::move(bars)));
    }
    return steps;
}
