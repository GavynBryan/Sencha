#include "logic/LogicMemberForms.h"

#include <core/text/ValueText.h>

#include <algorithm>
#include <format>
#include <vector>

// Members that are one plain setting: a mark, a switch, a number, a choice, a name.

namespace
{
JsonValue Marked(const LogicMemberView&)
{
    return JsonValue(true);
}

void MarkRows(const LogicMemberView& view, PropertyNode& into)
{
    // The mark that says what kind of step it is has nothing to set.
    if (&view.Member != view.Members.What)
        into.Children.push_back(ToggleProperty(view.Key, view.Label(), view.Written() != nullptr, view.Summary()));
}

bool SetSwitch(const LogicMemberEdit& edit, std::string_view value)
{
    const std::optional<bool> on = ParseToggle(value);
    return on && edit.Write(*on ? JsonValue(true) : JsonValue());
}

void ToggleRows(const LogicMemberView& view, PropertyNode& into)
{
    const JsonValue* written = view.Written();
    into.Children.push_back(ToggleProperty(view.Key, view.Label(),
                                           written != nullptr && written->IsBool() && written->AsBool(), view.Summary()));
}

constexpr std::string_view kSetBy = "param";
constexpr std::string_view kTyped = "Nothing";

void NumberRows(const LogicMemberView& view, PropertyNode& into)
{
    const JsonValue* written = view.Written();
    const std::string* setting = written != nullptr ? DataParameterName(*written) : nullptr;
    if (setting == nullptr)
        into.Children.push_back(TextProperty(
            view.Key, view.Label(),
            written != nullptr && written->IsNumber() ? NumberText(written->AsNumber()) : "", view.Summary()));
    const ReadableSource* settings = view.Members.Names.Source(kSetBy);
    if (setting == nullptr && (settings == nullptr || settings->Values.empty()))
        return;
    std::vector<std::string_view> offered{ kTyped };
    if (settings != nullptr)
        for (const ReadableValue& each : settings->Values)
            if (IsNumberKind(each.Field.Kind))
                offered.push_back(each.Name);
    into.Children.push_back(OpenChoiceProperty(std::format("{}.{}", view.Key, kSetBy), view.Label() + " set by",
                                               std::move(offered),
                                               setting != nullptr ? std::string_view(*setting) : kTyped));
}

bool IsBlank(std::string_view text)
{
    return text.find_first_not_of(' ') == std::string_view::npos;
}

bool SetNumberBy(const LogicMemberEdit& edit, std::string_view setting)
{
    const JsonValue* written = edit.View().Written();
    const bool typed = written == nullptr || DataParameterName(*written) == nullptr;
    if (setting == kTyped)
        return typed || edit.Write(edit.View().Stays() ? JsonValue(1.0) : JsonValue());
    const ReadableSource* settings = edit.Members.Names.Source(kSetBy);
    if (settings == nullptr)
        return false;
    const auto found = std::ranges::find(settings->Values, setting, &ReadableValue::Name);
    return found != settings->Values.end() && IsNumberKind(found->Field.Kind) && edit.Write(found->Written);
}

bool SetNumber(const LogicMemberEdit& edit, std::string_view value)
{
    if (edit.Part == kSetBy)
        return SetNumberBy(edit, value);
    if (IsBlank(value))
        return edit.Write(JsonValue());
    const std::optional<double> number = ParseNumber(value);
    return number && edit.Write(JsonValue(*number));
}

void ChoiceRows(const LogicMemberView& view, PropertyNode& into)
{
    std::vector<std::string_view> labels;
    std::string_view current = view.Member.Choices.front().Label;
    for (const LogicMemberChoice& choice : view.Member.Choices)
    {
        labels.push_back(choice.Label);
        if (choice.Name == view.Text())
            current = choice.Label;
    }
    into.Children.push_back(OpenChoiceProperty(view.Key, view.Label(), std::move(labels), current, view.Summary()));
}

// The first is what it is when left out, so it is written only where it has to be there.
bool SetChoice(const LogicMemberEdit& edit, std::string_view label)
{
    const auto chosen = std::ranges::find(edit.Member.Choices, label, &LogicMemberChoice::Label);
    if (chosen == edit.Member.Choices.end())
        return false;
    const bool leftOut = chosen == edit.Member.Choices.begin() && !edit.View().Stays();
    return edit.Write(leftOut ? JsonValue() : TextValue(chosen->Name));
}

JsonValue FirstChoice(const LogicMemberView& view)
{
    return TextValue(view.Member.Choices.front().Name);
}

void NameRows(const LogicMemberView& view, PropertyNode& into)
{
    into.Children.push_back(TextProperty(view.Key, view.Label(), view.Text(), view.Summary()));
}

bool SetName(const LogicMemberEdit& edit, std::string_view value)
{
    return edit.Write(IsBlank(value) ? JsonValue() : TextValue(value));
}

void ResultNameRows(const LogicMemberView& view, PropertyNode& into)
{
    if (!AnswersNothing(view.Owner, view.Members))
        NameRows(view, into);
}

bool SetResultName(const LogicMemberEdit& edit, std::string_view value)
{
    return !AnswersNothing(edit.Owner, edit.Members) && SetName(edit, value);
}

JsonValue EachOne(const LogicMemberView&)
{
    return TextValue("each");
}
} // namespace

const LogicMemberRowForm kMarkRows{ .Form = LogicMemberForm::Mark, .Rows = MarkRows, .Set = SetSwitch, .Starts = Marked };
const LogicMemberRowForm kToggleRows{ .Form = LogicMemberForm::Toggle, .Rows = ToggleRows, .Set = SetSwitch };
const LogicMemberRowForm kNumberRows{ .Form = LogicMemberForm::Number, .Rows = NumberRows, .Set = SetNumber };
const LogicMemberRowForm kChoiceRows{ .Form = LogicMemberForm::Choice, .Rows = ChoiceRows, .Set = SetChoice,
                                      .Starts = FirstChoice };
const LogicMemberRowForm kTagRows{ .Form = LogicMemberForm::Tag, .Rows = NameRows, .Set = SetName };
const LogicMemberRowForm kResultNameRows{ .Form = LogicMemberForm::ResultName, .Rows = ResultNameRows,
                                          .Set = SetResultName, .Starts = EachOne };
