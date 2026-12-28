#include "rehearsal/RehearsalDecisionsSection.h"

#include "properties/PropertyTree.h"
#include "properties/SettingProperties.h"
#include "vocabulary/AuthoredValueRows.h"

#include <authored/AuthoredQueryRegistry.h>
#include <authored/VerbRegistry.h>

#include <algorithm>
#include <format>
#include <optional>
#include <utility>

namespace
{
constexpr std::string_view kQuestions = "questions";
constexpr std::string_view kQuestion = "question.";
constexpr std::string_view kVerbs = "verbs";
constexpr std::string_view kVerb = "verb.";
constexpr std::string_view kResult = "result";
constexpr std::string_view kAhead = "ahead";
constexpr std::string_view kAnswer = "answer";
constexpr std::string_view kLeaveOpen = "leave_open";
constexpr std::string_view kRefuse = "refuse";
constexpr std::string_view kAccept = "accept";

std::string TitleOf(const RehearsedCall& call)
{
    const std::string given = call.Given.value_or("whatever it is given");
    return given.empty() ? call.Name : std::format("{}, {}", call.Name, given);
}

DataFieldSchema AnswerField(const DataFieldSchema& result, std::string label, std::string summary)
{
    DataFieldSchema field = result;
    field.Required = true;
    field.DisplayName = std::move(label);
    field.Summary = std::move(summary);
    return field;
}

DataFieldSchema AnswerFieldOf(const AuthoredQueryDefinition& query)
{
    return AnswerField(query.Result, "Answers",
                       "Until this is given it is not known: what waits for it goes on waiting, and an If goes its other way.");
}

DataFieldSchema AnswerFieldOf(const VerbDefinition& verb)
{
    return AnswerField(*verb.Result, "Answers with", "Until this is given it is what such a value starts at, or nothing where it starts at none.");
}

// An answer is a value there and then: nothing that would have to be asked for.
AuthoringNames NamesForAnswers(AuthoringNames names)
{
    std::erase_if(names.Sources, [](const ReadableSource& source) { return source.Kind->Member == "query"; });
    return names;
}

// The answers of queries, or for `Gives` of verbs, that are decided now.
const DecisionsByCall<RehearsedAnswer>& AnswersDecided(const LogicRehearsal& rehearsal, RehearsalActKind kind)
{
    const RehearsalStage& stage = rehearsal.Stage();
    return kind == RehearsalActKind::Answers ? stage.Queries().Answers : stage.Verbs().Results;
}

bool IsRefusing(const LogicRehearsal& rehearsal, const RehearsedCall& call)
{
    const std::optional<std::uint16_t>* decided = rehearsal.Stage().Verbs().Refusals.For(call);
    return decided != nullptr && decided->has_value();
}

template <typename Registry>
PropertyVerb DecideAheadVerb(const Registry& registry)
{
    PropertyVerb verb{ .Id = std::string(kAhead), .Label = "Decide Before It Asks" };
    for (const auto id : registry.Live())
    {
        verb.Choices.push_back(registry.Get(id)->Name);
        verb.ChoiceNotes.push_back(registry.Get(id)->Description);
    }
    return verb;
}

PropertyVerb RefuseVerb(const VerbDefinition& verb)
{
    PropertyVerb refuse{ .Id = std::string(kRefuse), .Label = "Refuse" };
    for (const VerbRefusalReason& reason : verb.Refusals)
    {
        refuse.Choices.push_back(reason.DisplayName);
        refuse.ChoiceNotes.push_back(reason.Description);
        refuse.ChoiceKeys.push_back(reason.Name);
    }
    return refuse;
}

template <typename List>
PropertyNode CallsRow(std::string_view key, std::string label, const List& list, PropertyVerb ahead)
{
    PropertyNode row = GroupProperty(std::string(key), std::move(label));
    row.Descriptor.Verbs = { std::move(ahead) };
    if (list.HadMore())
        row.Children.push_back(NoteProperty(std::format("{}_more", key), "",
                                            std::format("It asked for more than the {} that are listed. What you decide "
                                                        "for one whatever it is given goes for those too.",
                                                        List::kMost)));
    return row;
}
} // namespace

void RehearsalDecisionsSection::Follow()
{
    if (Rehearsal == nullptr)
        return;
    for (const RehearsalAct& act : Rehearsal->Script().Acts)
        if (act.Kind == RehearsalActKind::Answers)
            (void)Questions.Note({ .Call = act.Call() });
        else if (act.Kind == RehearsalActKind::Gives || act.Kind == RehearsalActKind::Refuses
                 || act.Kind == RehearsalActKind::Accepts)
            (void)Verbs.Note({ .Call = act.Call() });
    for (const RehearsedQueries::Asked& asked : Rehearsal->Stage().Queries().AskedSoFar().All())
        (void)Questions.Note({ .Call = asked.Call });
    for (const RehearsedVerbs::Asked& asked : Rehearsal->Stage().Verbs().AskedSoFar().All())
        (void)Verbs.Note({ .Call = asked.Call });
}

void RehearsalDecisionsSection::Forget()
{
    Questions = {};
    Verbs = {};
}

std::vector<PropertyNode> RehearsalDecisionsSection::Nodes() const
{
    if (Rehearsal == nullptr || !Rehearsal->CanGoOn())
        return {};
    const AuthoringNames names = NamesForAnswers(Rehearsal->Stage().Names());
    PropertyNode questions = CallsRow(kQuestions, "What it asks", Questions, DecideAheadVerb(*names.Queries));
    for (std::size_t i = 0; i < Questions.All().size(); ++i)
        questions.Children.push_back(QuestionRow(i, names));
    PropertyNode verbs = CallsRow(kVerbs, "What it has done", Verbs, DecideAheadVerb(*names.Verbs));
    for (std::size_t i = 0; i < Verbs.All().size(); ++i)
        verbs.Children.push_back(VerbRow(i, names));
    return { std::move(questions), std::move(verbs) };
}

PropertyNode RehearsalDecisionsSection::QuestionRow(std::size_t index, const AuthoringNames& names) const
{
    const Known& known = Questions.All()[index];
    const RehearsedCall& call = known.Call;
    const std::string key = std::format("{}{}", kQuestion, index);
    const AuthoredQueryDefinition* query = names.Query(call.Name);
    if (query == nullptr)
        return NoteProperty(key, TitleOf(call), "There is no such query now.");
    return AnswerRow(std::format("{}.{}", key, kResult), TitleOf(call), known, RehearsalActKind::Answers,
                     AnswerFieldOf(*query), names);
}

JsonValue RehearsalDecisionsSection::WrittenAnswer(const Known& known, RehearsalActKind kind, const DataFieldSchema& field,
                                            const AuthoringNames& names) const
{
    if (!known.Draft.IsNull())
        return known.Draft;
    const RehearsedAnswer* decided = AnswersDecided(*Rehearsal, kind).For(known.Call);
    return decided != nullptr ? decided->Written : StartingAuthoredValue(field, names).value_or(JsonValue{});
}

PropertyNode RehearsalDecisionsSection::AnswerRow(std::string key, std::string label, const Known& known, RehearsalActKind kind,
                                           const DataFieldSchema& field, const AuthoringNames& names) const
{
    const DecisionsByCall<RehearsedAnswer>& decided = AnswersDecided(*Rehearsal, kind);
    const bool isDecided = decided.For(known.Call) != nullptr;
    const bool isForJustThis = decided.ForJust(known.Call) != nullptr;
    const JsonValue written = WrittenAnswer(known, kind, field, names);
    PropertyNode row = AuthoredValueRow(key, { .Field = field, .Names = names }, written.IsNull() ? nullptr : &written);
    if (!isDecided)
        label += " (not decided)";
    else if (!isForJustThis)
        label += " (as for whatever it is given)";
    row.Descriptor.Label = std::move(label);
    if (!isForJustThis || !known.Draft.IsNull())
        row.Descriptor.Verbs.push_back({ .Id = std::string(kAnswer), .Label = "Answer This" });
    if (isForJustThis)
        row.Descriptor.Verbs.push_back({ .Id = std::string(kLeaveOpen), .Label = "Leave It Open" });
    return row;
}

PropertyNode RehearsalDecisionsSection::VerbRow(std::size_t index, const AuthoringNames& names) const
{
    const Known& known = Verbs.All()[index];
    const RehearsedCall& call = known.Call;
    const std::string key = std::format("{}{}", kVerb, index);
    const VerbDefinition* verb = names.Verb(call.Name);
    if (verb == nullptr)
        return NoteProperty(key, TitleOf(call), "There is no such verb now.");
    PropertyNode row = GroupProperty(key, TitleOf(call));
    const auto asked = std::ranges::find(Rehearsal->Stage().Verbs().AskedSoFar().All(), call, &RehearsedVerbs::Asked::Call);
    if (asked != Rehearsal->Stage().Verbs().AskedSoFar().All().end())
        row.Children.push_back(NoteProperty(key + ".last", "Last",
                                            asked->Answer.Accepted()
                                                ? "accepted"
                                                : DescribeVerbAnswer(*names.Verbs, asked->Verb, asked->Answer)));
    if (IsRefusing(*Rehearsal, call))
        row.Descriptor.Verbs = { { .Id = std::string(kAccept), .Label = "Accept" } };
    else if (!verb->Refusals.empty())
        row.Descriptor.Verbs = { RefuseVerb(*verb) };
    if (verb->Result)
        row.Children.push_back(AnswerRow(std::format("{}.{}", key, kResult), "Answers with", known,
                                         RehearsalActKind::Gives, AnswerFieldOf(*verb), names));
    return row;
}

std::optional<RehearsalDecisionsSection::Answering> RehearsalDecisionsSection::AnsweringAt(std::string_view key,
                                                                               const AuthoringNames& names)
{
    const auto about = [](CallList& list, const std::optional<PropertyKeyIndex>& at) {
        const bool isRow = at && at->Index < list.All().size() && at->Rest.starts_with(kResult);
        return isRow ? &list.All()[at->Index] : nullptr;
    };
    const auto partOf = [](const PropertyKeyIndex& at) {
        const std::string_view after = at.Rest.substr(kResult.size());
        return after.starts_with('.') ? after.substr(1) : after;
    };
    const std::optional<PropertyKeyIndex> question = ParsePropertyKeyIndex(key, kQuestion);
    if (Known* known = about(Questions, question))
        if (const AuthoredQueryDefinition* query = names.Query(known->Call.Name))
            return Answering{ *known, RehearsalActKind::Answers, AnswerFieldOf(*query), partOf(*question) };
    const std::optional<PropertyKeyIndex> asked = ParsePropertyKeyIndex(key, kVerb);
    if (Known* known = about(Verbs, asked))
        if (const VerbDefinition* verb = names.Verb(known->Call.Name); verb != nullptr && verb->Result)
            return Answering{ *known, RehearsalActKind::Gives, AnswerFieldOf(*verb), partOf(*asked) };
    return std::nullopt;
}

PropertyEditResult RehearsalDecisionsSection::CommitEdit(std::string_view key, std::string_view value)
{
    if (Rehearsal == nullptr)
        return PropertyEditResult::Gone;
    const AuthoringNames names = NamesForAnswers(Rehearsal->Stage().Names());
    std::optional<Answering> answering = AnsweringAt(key, names);
    if (!answering)
        return PropertyEditResult::Gone;
    const JsonValue written = WrittenAnswer(answering->About, answering->Kind, answering->Field, names);
    std::optional<JsonValue> edited = EditedAuthoredValue({ .Field = answering->Field, .Names = names },
                                                          written.IsNull() ? nullptr : &written, answering->Part, value);
    if (!edited)
        return PropertyEditResult::Refused;
    answering->About.Draft = std::move(*edited);
    return PropertyEditResult::Applied;
}

PropertyEditResult RehearsalDecisionsSection::Act(std::string_view key, std::string_view verb, std::string_view choice)
{
    if (Rehearsal == nullptr)
        return PropertyEditResult::Gone;
    if (verb == kAhead && key == kQuestions)
        return DecideAhead(Questions, choice);
    if (verb == kAhead && key == kVerbs)
        return DecideAhead(Verbs, choice);
    if (verb == kAnswer || verb == kLeaveOpen)
        return AnswerOrLeaveOpen(key, verb);
    const std::optional<PropertyKeyIndex> at = ParsePropertyKeyIndex(key, kVerb);
    if (!at || at->Index >= Verbs.All().size())
        return PropertyEditResult::Gone;
    return RefuseOrAccept(Verbs.All()[at->Index].Call, verb, choice);
}

PropertyEditResult RehearsalDecisionsSection::DecideAhead(CallList& list, std::string_view name)
{
    const RehearsedCall whateverItIsGiven{ .Name = std::string(name) };
    return list.Note({ .Call = whateverItIsGiven }) != nullptr ? PropertyEditResult::Applied : PropertyEditResult::Refused;
}

PropertyEditResult RehearsalDecisionsSection::AnswerOrLeaveOpen(std::string_view key, std::string_view verb)
{
    const AuthoringNames names = NamesForAnswers(Rehearsal->Stage().Names());
    std::optional<Answering> answering = AnsweringAt(key, names);
    if (!answering)
        return PropertyEditResult::Gone;
    const RehearsedCall call = answering->About.Call;
    JsonValue with;
    if (verb == kAnswer)
        with = WrittenAnswer(answering->About, answering->Kind, answering->Field, names);
    if (verb == kAnswer && with.IsNull())
        return PropertyEditResult::Refused;
    answering->About.Draft = {};
    Rehearsal->Act({ { .Kind = answering->Kind, .Of = call.Name, .Given = call.Given, .With = std::move(with) } });
    return PropertyEditResult::Applied;
}

PropertyEditResult RehearsalDecisionsSection::RefuseOrAccept(const RehearsedCall& call, std::string_view verb,
                                                      std::string_view reason)
{
    if (verb != kRefuse && verb != kAccept)
        return PropertyEditResult::Gone;
    RehearsalAct act{ .Kind = RehearsalActKind::Accepts, .Of = call.Name, .Given = call.Given };
    if (verb == kRefuse)
    {
        act.Kind = RehearsalActKind::Refuses;
        act.With = JsonValue(std::string(reason));
    }
    Rehearsal->Act({ std::move(act) });
    return PropertyEditResult::Applied;
}
