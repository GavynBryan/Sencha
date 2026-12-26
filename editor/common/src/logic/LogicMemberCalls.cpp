#include "logic/LogicMemberForms.h"

#include "vocabulary/AuthoredConstantText.h"
#include "vocabulary/AuthoredSettingRows.h"
#include "vocabulary/AuthoredValueRows.h"

#include <logic/graph/LogicGraphDesc.h>
#include <logic/steps/HeardEvent.h>

#include <algorithm>
#include <format>
#include <vector>

// Members that name a verb, an event or a graph, and what it is given.

namespace
{
using NamedVerbs = std::vector<const VerbDefinition*>;

NamedVerbs VerbsOfKind(const AuthoringNames& names, VerbKind kind)
{
    NamedVerbs verbs;
    if (names.Verbs != nullptr)
        for (const VerbId id : names.Verbs->Live())
            if (const VerbDefinition* verb = names.Verbs->Get(id); verb->Kind == kind)
                verbs.push_back(verb);
    return verbs;
}

DataFieldSchema GraphField()
{
    DataFieldSchema graph = MakeDataField(DataFieldKind::DataAssetRef, "graph", "Graph");
    graph.Reference.DataSubtype = std::string(kLogicGraphType);
    return graph;
}

std::optional<LogicGraphInterface> GraphNamed(const JsonValue& owner, const LogicStepMember& member,
                                              const LogicMembers& members)
{
    const JsonValue* graph = FindMember(owner, member.Name);
    return graph != nullptr && members.Place.Graphs != nullptr ? (*members.Place.Graphs)(ReadMemberString(*graph, "data"))
                                                               : std::nullopt;
}

template <typename Visit>
auto FirstMember(const LogicMembers& members, Visit&& visit) -> decltype(visit(*members.What))
{
    if (members.What != nullptr)
        if (auto found = visit(*members.What))
            return found;
    for (const LogicStepMember& member : members.Others)
        if (auto found = visit(member))
            return found;
    return {};
}

const VerbDefinition* VerbNamed(const JsonValue& owner, const LogicMembers& members)
{
    return FirstMember(members, [&](const LogicStepMember& member) {
        const bool names = member.Form == LogicMemberForm::Verb || member.Form == LogicMemberForm::Lease;
        return names ? members.Names.Verb(ReadMemberString(owner, member.Name)) : nullptr;
    });
}

// The arguments that what is now named also takes are kept, and what it needs beside them starts.
void KeepWhatStillFits(const LogicMemberEdit& edit)
{
    const std::optional<DataFieldSchema> contract = LogicContractOf(edit.Owner, edit.Members);
    for (const LogicStepMember& member : edit.Members.Others)
    {
        if (member.Form != LogicMemberForm::Fields && member.Form != LogicMemberForm::Matches)
            continue;
        const JsonValue* given = FindMember(edit.Owner, member.Name);
        JsonValue fields = contract && member.Form == LogicMemberForm::Fields
            ? StartingAuthoredFields(*contract, edit.Members.Names)
            : JsonValue(JsonValue::Object{});
        if (contract && given != nullptr)
            for (const DataFieldSchema& field : contract->Children)
                if (const JsonValue* kept = FindMember(*given, field.Key))
                    SetMember(fields, field.Key, *kept);
        if (fields.AsObject().empty())
            EraseMember(edit.Owner, member.Name);
        else
            SetMember(edit.Owner, member.Name, std::move(fields));
    }
    if (AnswersNothing(edit.Owner, edit.Members))
        for (const LogicStepMember& member : edit.Members.Others)
            if (member.Form == LogicMemberForm::ResultName)
                EraseMember(edit.Owner, member.Name);
}

std::string VerbSummary(const VerbDefinition& verb)
{
    std::string summary = verb.Description;
    for (std::size_t i = 0; i < verb.Refusals.size(); ++i)
        summary += (i == 0 ? "\nMay refuse: " : ", ") + verb.Refusals[i].Name;
    if (verb.Result.has_value())
        summary += std::format("\nAnswers: {}", DataFieldKindName(UnwrapDataField(*verb.Result).Kind));
    return summary;
}

template <VerbKind Kind>
void VerbRows(const LogicMemberView& view, PropertyNode& into)
{
    std::vector<std::string_view> offered;
    for (const VerbDefinition* verb : VerbsOfKind(view.Members.Names, Kind))
        offered.push_back(verb->Name);
    const std::string name = view.Text();
    const VerbDefinition* verb = view.Members.Names.Verb(name);
    into.Children.push_back(OpenChoiceProperty(view.Key, "Verb", std::move(offered), name,
                                               verb != nullptr ? VerbSummary(*verb) : "Not declared here."));
}

template <VerbKind Kind>
bool SetVerb(const LogicMemberEdit& edit, std::string_view value)
{
    const VerbDefinition* verb = edit.Members.Names.Verb(value);
    if (verb == nullptr || verb->Kind != Kind || !edit.Write(TextValue(value)))
        return false;
    KeepWhatStillFits(edit);
    return true;
}

constexpr std::string_view kNoEvent = "Nothing";

void EventRows(const LogicMemberView& view, PropertyNode& into)
{
    std::vector<std::string_view> offered;
    if (!view.Stays())
        offered.push_back(kNoEvent);
    if (view.Members.Names.Events != nullptr)
        for (const AuthoredEventId id : view.Members.Names.Events->Live())
            offered.push_back(view.Members.Names.Events->Get(id)->Name);
    const std::string name = view.Text();
    const AuthoredEventDefinition* event = view.Members.Names.Event(name);
    into.Children.push_back(OpenChoiceProperty(view.Key, "Event", std::move(offered),
                                               name.empty() && !view.Stays() ? kNoEvent : std::string_view(name),
                                               event != nullptr ? event->Description : view.Summary()));
}

bool SetEvent(const LogicMemberEdit& edit, std::string_view value)
{
    const bool none = value == kNoEvent && !edit.View().Stays();
    if ((!none && edit.Members.Names.Event(value) == nullptr) || !edit.Write(none ? JsonValue() : TextValue(value)))
        return false;
    KeepWhatStillFits(edit);
    if (none)
        for (const std::string_view member : kHeardOfEvent)
            EraseMember(edit.Owner, member);
    return true;
}

void GraphRows(const LogicMemberView& view, PropertyNode& into)
{
    const JsonValue* written = view.Written();
    into.Children.push_back(AuthoredConstantRow(view.Key, "Graph", GraphField(),
                                                written != nullptr ? *written : JsonValue()));
}

bool SetGraph(const LogicMemberEdit& edit, std::string_view value)
{
    if (!edit.Write(AuthoredConstantFromText(GraphField(), value)))
        return false;
    KeepWhatStillFits(edit);
    return true;
}

JsonValue NoGraph(const LogicMemberView&)
{
    return DefaultAuthoredConstant(GraphField());
}

std::vector<AuthoredParameter> ParametersOf(const JsonValue& owner, const LogicMembers& members)
{
    const auto graph = FirstMember(members, [&](const LogicStepMember& member) {
        return member.Form == LogicMemberForm::Graph ? GraphNamed(owner, member, members) : std::nullopt;
    });
    return graph ? graph->Parameters : std::vector<AuthoredParameter>{};
}

void GraphSettingsRows(const LogicMemberView& view, PropertyNode& into)
{
    const std::vector<AuthoredParameter> declared = ParametersOf(view.Owner, view.Members);
    const JsonValue* given = view.Written();
    if (!declared.empty() || given != nullptr)
        into.Children.push_back(AuthoredSettingsRow(view.Key, view.Label(), view.Summary(), declared, given));
}

bool SetGraphSetting(const LogicMemberEdit& edit, std::string_view value)
{
    const JsonValue* given = FindMember(edit.Owner, edit.Member.Name);
    return edit.Write(EditedAuthoredSettings(ParametersOf(edit.Owner, edit.Members), given, edit.Part, value));
}

// What an event must carry to be heard: any of its fields may be left out.
DataFieldSchema EachLeftOut(DataFieldSchema contract)
{
    for (DataFieldSchema& field : contract.Children)
        field.Required = false;
    return contract;
}

std::optional<DataFieldSchema> FieldsOf(const LogicStepMember& member, const JsonValue& owner, const LogicMembers& members)
{
    std::optional<DataFieldSchema> contract = LogicContractOf(owner, members);
    return contract && member.Form == LogicMemberForm::Matches ? std::optional(EachLeftOut(std::move(*contract))) : contract;
}

void FieldsRows(const LogicMemberView& view, PropertyNode& into)
{
    if (const std::optional<DataFieldSchema> contract = FieldsOf(view.Member, view.Owner, view.Members))
        AppendAuthoredFieldRows(view.Key, *contract, view.Written(), view.Members.Names, into);
}

void MatchesRows(const LogicMemberView& view, PropertyNode& into)
{
    PropertyNode group = GroupProperty(view.Key, "Carrying exactly");
    group.Descriptor.Tooltip = view.Summary();
    group.Descriptor.Folded = view.Written() == nullptr;
    FieldsRows(view, group);
    if (!group.Children.empty())
        into.Children.push_back(std::move(group));
}

bool SetField(const LogicMemberEdit& edit, std::string_view value)
{
    const std::optional<DataFieldSchema> contract = FieldsOf(edit.Member, edit.Owner, edit.Members);
    if (!contract
        || !SetAuthoredField(edit.Owner, edit.Member.Name, *contract, edit.Part, value, edit.Members.Names))
        return false;
    if (FindMember(edit.Owner, edit.Member.Name)->AsObject().empty())
        EraseMember(edit.Owner, edit.Member.Name);
    return true;
}
} // namespace

std::optional<DataFieldSchema> LogicContractOf(const JsonValue& owner, const LogicMembers& members)
{
    if (const VerbDefinition* verb = VerbNamed(owner, members))
        return verb->Arguments;
    return FirstMember(members, [&](const LogicStepMember& member) -> std::optional<DataFieldSchema> {
        if (member.Form == LogicMemberForm::Event)
            if (const AuthoredEventDefinition* event = members.Names.Event(ReadMemberString(owner, member.Name)))
                return event->Payload;
        if (member.Form == LogicMemberForm::Graph)
            if (std::optional<LogicGraphInterface> graph = GraphNamed(owner, member, members))
                return std::move(graph->Slots);
        return std::nullopt;
    });
}

bool AnswersNothing(const JsonValue& owner, const LogicMembers& members)
{
    const VerbDefinition* verb = VerbNamed(owner, members);
    return verb != nullptr && !verb->Result.has_value();
}

const LogicMemberRowForm kVerbRows{ .Form = LogicMemberForm::Verb, .Rows = VerbRows<VerbKind::Instant>,
                                    .Set = SetVerb<VerbKind::Instant> };
const LogicMemberRowForm kLeaseRows{ .Form = LogicMemberForm::Lease, .Rows = VerbRows<VerbKind::Lease>,
                                     .Set = SetVerb<VerbKind::Lease> };
const LogicMemberRowForm kEventRows{ .Form = LogicMemberForm::Event, .Rows = EventRows, .Set = SetEvent };
const LogicMemberRowForm kGraphRows{ .Form = LogicMemberForm::Graph, .Rows = GraphRows, .Set = SetGraph,
                                     .Starts = NoGraph };
const LogicMemberRowForm kGraphSettingsRows{ .Form = LogicMemberForm::GraphSettings, .Rows = GraphSettingsRows,
                                             .Set = SetGraphSetting };
const LogicMemberRowForm kFieldsRows{ .Form = LogicMemberForm::Fields, .Rows = FieldsRows, .Set = SetField };
const LogicMemberRowForm kMatchesRows{ .Form = LogicMemberForm::Matches, .Rows = MatchesRows, .Set = SetField };
