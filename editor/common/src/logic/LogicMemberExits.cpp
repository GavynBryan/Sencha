#include "logic/LogicExitRows.h"
#include "logic/LogicMemberForms.h"

#include <algorithm>
#include <format>
#include <vector>

// Members that say where the flow goes: one exit, or one for each reason a verb refuses for.

namespace
{
constexpr std::string_view kNext = "next";
constexpr std::string_view kAnyReason = "*";
constexpr std::string_view kEnds = "Ends";
constexpr std::string_view kGoesOn = "Goes on";

LogicExitView ExitOf(const LogicMemberView& view)
{
    const bool chosen = view.Stays() || view.Member.Name.empty();
    return { .Place = view.Members.Place,
             .Key = view.Key,
             .Label = view.Label(),
             .Tooltip = view.Summary(),
             .Name = std::string(view.Member.Name),
             .Written = view.Written(),
             .LeftOut = chosen ? std::string_view() : view.Member.Name == kNext ? kEnds : kGoesOn };
}

void ExitRow(const LogicMemberView& view, PropertyNode& into)
{
    view.Members.Place.Exits.Append(ExitOf(view), into);
}

bool SetExit(const LogicMemberEdit& edit, std::string_view value)
{
    return edit.Write(edit.Members.Place.Exits.Edited(ExitOf(edit.View()), edit.Part, value));
}

bool ActOnExit(const LogicMemberEdit& edit, std::string_view verb, std::string_view choice)
{
    return edit.Write(edit.Members.Place.Exits.Acted(ExitOf(edit.View()), edit.Part, verb, choice));
}

struct RefusalReason
{
    std::string Name;
    std::string Label;
    std::string Summary;
};

// Those the verb declares, any other failure, then what is written for a reason it does not declare.
std::vector<RefusalReason> ReasonsOf(const LogicMemberView& view)
{
    std::vector<RefusalReason> reasons;
    const VerbDefinition* verb = view.Members.What != nullptr
        ? view.Members.Names.Verb(ReadMemberString(view.Owner, view.Members.What->Name))
        : nullptr;
    if (verb != nullptr)
        for (const VerbRefusalReason& reason : verb->Refusals)
            reasons.push_back({ reason.Name, reason.DisplayName.empty() ? reason.Name : reason.DisplayName,
                                reason.Description });
    reasons.push_back({ std::string(kAnyReason), "Any other failure", {} });
    if (const JsonValue* written = view.Written(); written != nullptr && written->IsObject())
        for (const auto& [name, exit] : written->AsObject())
            if (std::ranges::find(reasons, name, &RefusalReason::Name) == reasons.end())
                reasons.push_back({ name, name, "Not a reason it refuses for." });
    return reasons;
}

LogicExitView ExitFor(const RefusalReason& reason, const LogicMemberView& view)
{
    const JsonValue* written = view.Written();
    return { .Place = view.Members.Place,
             .Key = std::format("{}.{}", view.Key, reason.Name),
             .Label = reason.Label,
             .Tooltip = reason.Summary,
             .Name = reason.Name,
             .Written = written != nullptr ? FindMember(*written, reason.Name) : nullptr,
             .LeftOut = kGoesOn };
}

void RefusalRows(const LogicMemberView& view, PropertyNode& into)
{
    PropertyNode group = GroupProperty(view.Key, view.Label());
    group.Descriptor.Tooltip = view.Summary();
    group.Descriptor.Folded = view.Written() == nullptr;
    for (const RefusalReason& reason : ReasonsOf(view))
        view.Members.Place.Exits.Append(ExitFor(reason, view), group);
    into.Children.push_back(std::move(group));
}

// Edits the exit for the reason `edit.Part` begins with.
template <typename Change>
bool ChangeRefusal(const LogicMemberEdit& edit, Change&& change)
{
    const std::size_t dot = edit.Part.find('.');
    const std::vector<RefusalReason> reasons = ReasonsOf(edit.View());
    const auto reason = std::ranges::find(reasons, edit.Part.substr(0, dot), &RefusalReason::Name);
    if (reason == reasons.end())
        return false;
    std::optional<JsonValue> exit = change(ExitFor(*reason, edit.View()),
                                           dot != std::string_view::npos ? edit.Part.substr(dot + 1) : std::string_view());
    if (!exit)
        return false;
    const JsonValue* written = FindMember(edit.Owner, edit.Member.Name);
    JsonValue exits = written != nullptr && written->IsObject() ? *written : JsonValue(JsonValue::Object{});
    if (exit->IsNull())
        EraseMember(exits, reason->Name);
    else
        SetMember(exits, reason->Name, std::move(*exit));
    return edit.Write(exits.AsObject().empty() ? JsonValue() : std::move(exits));
}

bool SetRefusal(const LogicMemberEdit& edit, std::string_view value)
{
    return ChangeRefusal(edit, [&](const LogicExitView& exit, std::string_view part) {
        return exit.Place.Exits.Edited(exit, part, value);
    });
}

bool ActOnRefusal(const LogicMemberEdit& edit, std::string_view verb, std::string_view choice)
{
    return ChangeRefusal(edit, [&](const LogicExitView& exit, std::string_view part) {
        return exit.Place.Exits.Acted(exit, part, verb, choice);
    });
}
} // namespace

const LogicMemberRowForm kExitRows{ .Form = LogicMemberForm::Exit, .Rows = ExitRow, .Set = SetExit, .Act = ActOnExit };
const LogicMemberRowForm kRefusalExitsRows{ .Form = LogicMemberForm::RefusalExits, .Rows = RefusalRows,
                                            .Set = SetRefusal, .Act = ActOnRefusal };
