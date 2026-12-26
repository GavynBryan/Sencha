#include "decision/SituationProperties.h"

#include "decision/DecisionTrial.h"
#include "properties/SettingProperties.h"
#include "text/PathLeaf.h"

#include <core/text/ValueText.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <iterator>
#include <limits>

namespace
{
constexpr std::string_view kState = "state";
constexpr std::string_view kStateSeconds = "state_seconds";
constexpr std::string_view kRunning = "running";
constexpr std::string_view kRunningSeconds = "running_seconds";
constexpr std::string_view kAbility = "ability";
constexpr std::string_view kDraw = "draw";
constexpr std::string_view kAskedPrefix = "asked:";
constexpr std::string_view kClaimPrefix = "claim:";
constexpr std::string_view kPlacePrefix = "place:";
constexpr std::string_view kNoAnswer = "no_answer";
constexpr std::string_view kDrawAgain = "again";

constexpr std::string_view kNothing = "Nothing";
constexpr double kMostSeconds = 3600.0;

// In the order of RunningAbility.
constexpr std::array<std::string_view, 2> kAbilityChoices{ "Still runs", "Has just ended" };

enum class YesNo : std::uint8_t
{
    No,
    Yes,
    NoAnswer,
};
constexpr std::array<std::string_view, 3> kYesNoChoices{ "No", "Yes", "No answer" };

YesNo YesNoOf(const std::optional<double>& answer)
{
    if (!answer)
        return YesNo::NoAnswer;
    return *answer != 0.0 ? YesNo::Yes : YesNo::No;
}

std::string Labelled(const TrialQuestion& question)
{
    return question.Units.empty() ? question.Words : std::format("{} ({})", question.Words, question.Units);
}

PropertyNode AskedProperty(std::string key, const TrialQuestion& question, const std::optional<double>& answer)
{
    if (question.Kind == DataFieldKind::Bool)
        return ChoiceProperty(std::move(key), question.Words, kYesNoChoices, static_cast<std::size_t>(YesNoOf(answer)));
    PropertyNode node = NumberProperty(std::move(key), Labelled(question), answer.value_or(0.0),
                                       question.Limits.Minimum.value_or(0.0), question.Limits.Maximum.value_or(-1.0),
                                       question.Kind == DataFieldKind::Int ? 1.0 : 0.1);
    if (question.Source == TrialAnswerSource::TacticClock)
        node.Descriptor.Tooltip = std::format("Reads as {:g} while such a tactic runs, and when none has.", kNeverSeconds);
    else if (answer)
        node.Descriptor.Verbs.push_back({ .Id = std::string(kNoAnswer), .Label = "No answer" });
    if (!answer)
    {
        node.Value.clear();
        node.Descriptor.Tooltip = "It has no answer; give it a number and it has one.";
    }
    return node;
}

// Which of the trial's questions `key` names.
std::optional<std::uint32_t> AskedAt(const DecisionTrial& trial, std::string_view key)
{
    if (!key.starts_with(kAskedPrefix))
        return std::nullopt;
    key.remove_prefix(kAskedPrefix.size());
    std::uint32_t index = 0;
    const auto [end, error] = std::from_chars(key.data(), key.data() + key.size(), index);
    const bool whole = error == std::errc{} && end == key.data() + key.size();
    return whole && index < trial.Questions().size() ? std::optional(index) : std::nullopt;
}

struct GivenAnswer
{
    // None when the question is given to have no answer.
    std::optional<double> Value;
};

std::optional<GivenAnswer> AnswerFromYesNo(std::string_view value)
{
    const std::optional<std::size_t> choice = ParseChoice(value, kYesNoChoices);
    if (!choice)
        return std::nullopt;
    const auto said = static_cast<YesNo>(*choice);
    return said == YesNo::NoAnswer ? GivenAnswer{} : GivenAnswer{ said == YesNo::Yes ? 1.0 : 0.0 };
}

std::optional<GivenAnswer> AnswerFromNumber(const DataNumericConstraints& limits, std::string_view value)
{
    const std::optional<double> number = ParseNumber(value);
    if (!number)
        return std::nullopt;
    constexpr double kEndless = std::numeric_limits<double>::infinity();
    return GivenAnswer{ std::clamp(*number, limits.Minimum.value_or(-kEndless), limits.Maximum.value_or(kEndless)) };
}

PropertyEditResult SetSeconds(float& seconds, std::string_view value)
{
    const std::optional<double> number = ParseNumber(value, 0.0, kMostSeconds);
    if (!number)
        return PropertyEditResult::Refused;
    seconds = static_cast<float>(*number);
    return PropertyEditResult::Applied;
}

// A switch that is on for whatever `names` does not list.
PropertyEditResult SwitchUnlisted(std::set<std::string>& names, std::string_view name, std::string_view value)
{
    const std::optional<bool> on = ParseToggle(value);
    if (!on)
        return PropertyEditResult::Refused;
    if (*on)
        names.erase(std::string(name));
    else
        names.emplace(name);
    return PropertyEditResult::Applied;
}
} // namespace

PropertyNode SituationProperties::Doing() const
{
    const DecisionStateGraph& graph = Trial.Graph();
    const BoundDecisionState& state = graph.States[Trial.StateOf(Situation)];
    PropertyNode doing = GroupProperty("situation.doing", "It is");
    if (graph.States.size() > 1)
    {
        std::vector<std::string_view> states;
        for (const BoundDecisionState& each : graph.States)
            states.push_back(each.Name);
        doing.Children.push_back(ChoiceProperty(std::string(kState), "In state", states, Trial.StateOf(Situation)));
    }
    if (graph.States.size() > 1 || !graph.StateTimeQuestions.empty())
        doing.Children.push_back(NumberProperty(std::string(kStateSeconds), "In its state for (s)", Situation.StateSeconds, 0.0, kMostSeconds, 0.1));
    std::vector<std::string_view> tactics{ kNothing };
    for (std::uint32_t option = state.Tactics.First; state.Tactics.Contains(option); ++option)
        tactics.push_back(graph.Tactics[option].Name);
    const std::optional<std::uint32_t> running = Trial.RunningIn(Situation);
    doing.Children.push_back(ChoiceProperty(std::string(kRunning), "Running", tactics,
                                            running ? *running - state.Tactics.First + 1 : 0));
    if (running)
    {
        doing.Children.push_back(NumberProperty(std::string(kRunningSeconds), "Since (s)", Situation.RunningSeconds, 0.0, kMostSeconds, 0.1));
        doing.Children.push_back(ChoiceProperty(std::string(kAbility), "Its ability", kAbilityChoices,
                                                static_cast<std::size_t>(Situation.Ability)));
    }
    if (state.Tactics.Mode == SelectionMode::PickFromBand)
    {
        PropertyNode draw = NoteProperty(std::string(kDraw), "Draw", std::format("{}", Situation.Draw + 1));
        draw.Descriptor.Tooltip = "This state picks one of those near the best, a new draw at each decision.";
        draw.Descriptor.Verbs.push_back({ .Id = std::string(kDrawAgain), .Label = "Draw again" });
        doing.Children.push_back(std::move(draw));
    }
    return doing;
}

PropertyNode SituationProperties::Knows() const
{
    PropertyNode knows = GroupProperty("situation.knows", "It finds that");
    for (std::uint32_t index = 0; index < Trial.Questions().size(); ++index)
    {
        const TrialQuestion& question = Trial.Questions()[index];
        if (question.Source != TrialAnswerSource::Agent)
            knows.Children.push_back(AskedProperty(std::format("{}{}", kAskedPrefix, index), question, AnswerIn(Situation, question)));
    }
    return knows;
}

PropertyNode SituationProperties::Allowed() const
{
    std::vector<PropertyNode> claims;
    std::vector<PropertyNode> places;
    for (std::uint32_t option = 0; option < Trial.Graph().Tactics.size(); ++option)
    {
        const DecisionAction& action = Trial.ActionOf(option);
        const std::string claim = std::format("{}{}", kClaimPrefix, action.Claim.Tag);
        if (!action.Claim.Tag.empty() && std::ranges::find(claims, claim, &PropertyNode::Key) == claims.end())
            claims.push_back(ToggleProperty(claim, std::format("Others leave it a place in {}", action.Claim.Tag),
                                            !Situation.FullClaims.contains(action.Claim.Tag)));
        if (!action.Position.empty() && Trial.PlaceName(option) == Trial.Graph().TacticNames[option])
            places.push_back(ToggleProperty(std::format("{}{}", kPlacePrefix, Trial.PlaceName(option)),
                                            std::format("{} finds a place to go", Trial.Graph().Tactics[option].Name),
                                            !Situation.NowhereToGo.contains(Trial.PlaceName(option)),
                                            std::format("Chosen by {}", PathLeaf(action.Position))));
    }
    PropertyNode allowed = GroupProperty("situation.allowed", "There is room for it", std::move(claims));
    allowed.Children.insert(allowed.Children.end(), std::make_move_iterator(places.begin()), std::make_move_iterator(places.end()));
    return allowed;
}

std::vector<PropertyNode> SituationProperties::Nodes() const
{
    if (!Trial.IsBound())
        return { NoteProperty("unbound", "Situation", Trial.Problem()) };
    std::vector<PropertyNode> nodes{ Doing(), Knows(), Allowed() };
    std::erase_if(nodes, [](const PropertyNode& node) { return node.Children.empty(); });
    return nodes;
}

PropertyEditResult SituationProperties::CommitAnswer(std::string_view key, std::string_view value)
{
    const std::optional<std::uint32_t> asked = AskedAt(Trial, key);
    if (!asked)
        return PropertyEditResult::Gone;
    const TrialQuestion& question = Trial.Questions()[*asked];
    const std::optional<GivenAnswer> answer =
        question.Kind == DataFieldKind::Bool ? AnswerFromYesNo(value) : AnswerFromNumber(question.Limits, value);
    if (!answer)
        return PropertyEditResult::Refused;
    Situation.Answers[question.Words] = answer->Value;
    return PropertyEditResult::Applied;
}

PropertyEditResult SituationProperties::CommitEdit(std::string_view key, std::string_view value)
{
    if (!Trial.IsBound())
        return PropertyEditResult::Gone;
    if (key == kState)
    {
        Situation.State = std::string(value);
        return PropertyEditResult::Applied;
    }
    if (key == kStateSeconds)
        return SetSeconds(Situation.StateSeconds, value);
    if (key == kRunning)
    {
        Situation.Running = value == kNothing ? std::string() : std::string(value);
        return PropertyEditResult::Applied;
    }
    if (key == kRunningSeconds)
        return SetSeconds(Situation.RunningSeconds, value);
    if (key == kAbility)
    {
        const std::optional<std::size_t> choice = ParseChoice(value, kAbilityChoices);
        if (!choice)
            return PropertyEditResult::Refused;
        Situation.Ability = static_cast<RunningAbility>(*choice);
        return PropertyEditResult::Applied;
    }
    if (key.starts_with(kClaimPrefix))
        return SwitchUnlisted(Situation.FullClaims, key.substr(kClaimPrefix.size()), value);
    if (key.starts_with(kPlacePrefix))
        return SwitchUnlisted(Situation.NowhereToGo, key.substr(kPlacePrefix.size()), value);
    return CommitAnswer(key, value);
}

PropertyEditResult SituationProperties::Act(std::string_view key, std::string_view verb, std::string_view)
{
    if (key == kDraw && verb == kDrawAgain)
    {
        ++Situation.Draw;
        return PropertyEditResult::Applied;
    }
    const std::optional<std::uint32_t> asked = Trial.IsBound() && verb == kNoAnswer ? AskedAt(Trial, key) : std::nullopt;
    if (!asked)
        return PropertyEditResult::Gone;
    Situation.Answers[Trial.Questions()[*asked].Words] = std::nullopt;
    return PropertyEditResult::Applied;
}
