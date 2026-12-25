#include "logic/LogicMemberForms.h"

#include "data/DataArrayEdit.h"
#include "properties/PropertyMoveVerbs.h"
#include "properties/PropertyTree.h"

#include <format>

// A member that lists several alike: the options of a choice, the branches of a join.

namespace
{
// An element of one member with no name is that member's value itself.
bool IsAlone(const LogicStepMember& list)
{
    return list.Each.size() == 1 && list.Each.front().Name.empty();
}

LogicMembers MembersOfEach(const LogicStepMember& list, const LogicMembers& members)
{
    return { .What = nullptr, .Others = list.Each, .Place = members.Place, .Names = members.Names };
}

JsonValue AsOwner(const LogicStepMember& list, const JsonValue& element)
{
    return IsAlone(list) ? JsonValue(JsonValue::Object{ { std::string(), element } }) : element;
}

JsonValue AsElement(const LogicStepMember& list, const JsonValue& owner)
{
    if (!IsAlone(list))
        return owner;
    const JsonValue* element = FindMember(owner, {});
    return element != nullptr ? *element : TextValue({});
}

const JsonValue::Array& ElementsOf(const JsonValue* list)
{
    static const JsonValue::Array kNone;
    return list != nullptr && list->IsArray() ? list->AsArray() : kNone;
}

PropertyNode ElementRow(const LogicMemberView& view, std::size_t index)
{
    const std::string key = std::format("{}.{}", view.Key, index);
    PropertyNode row = GroupProperty(key, std::format("{}.", index + 1));
    AppendLogicMemberRows(key, AsOwner(view.Member, ElementsOf(view.Written())[index]),
                          MembersOfEach(view.Member, view.Members), row);
    if (!IsAlone(view.Member))
        return row;
    PropertyNode alone = std::move(row.Children.front());
    alone.Descriptor.Label = std::format("{} {}", alone.Descriptor.Label, index + 1);
    return alone;
}

void ListRows(const LogicMemberView& view, PropertyNode& into)
{
    PropertyNode list = GroupProperty(view.Key, view.Label());
    list.Descriptor.Tooltip = view.Summary();
    list.Descriptor.Verbs.push_back({ .Id = "add", .Label = "Add" });
    const std::size_t count = ElementsOf(view.Written()).size();
    for (std::size_t i = 0; i < count; ++i)
    {
        PropertyNode& row = list.Children.emplace_back(ElementRow(view, i));
        AppendMoveVerbs(row.Descriptor.Verbs, i, count);
        row.Descriptor.Verbs.push_back({ .Id = "remove", .Label = "Remove", .Removes = true });
    }
    into.Children.push_back(std::move(list));
}

template <typename Change>
bool ChangeElement(const LogicMemberEdit& edit, std::size_t index, Change&& change)
{
    JsonValue& list = *FindMember(edit.Owner, edit.Member.Name);
    JsonValue owner = AsOwner(edit.Member, list.AsArray()[index]);
    const bool changed = change(owner, MembersOfEach(edit.Member, edit.Members));
    if (changed)
        list.AsArray()[index] = AsElement(edit.Member, owner);
    return changed;
}

std::optional<PropertyKeyIndex> ElementAt(const LogicMemberEdit& edit)
{
    const std::optional<PropertyKeyIndex> at = ParsePropertyKeyIndex(edit.Part, {});
    return at && at->Index < ElementsOf(FindMember(edit.Owner, edit.Member.Name)).size() ? at : std::nullopt;
}

bool SetElement(const LogicMemberEdit& edit, std::string_view value)
{
    const std::optional<PropertyKeyIndex> at = ElementAt(edit);
    return at && ChangeElement(edit, at->Index, [&](JsonValue& owner, const LogicMembers& members) {
               return SetLogicMember(owner, members, at->Rest, value);
           });
}

bool AddElement(const LogicMemberEdit& edit)
{
    JsonValue owner(JsonValue::Object{});
    StartLogicMembers(owner, MembersOfEach(edit.Member, edit.Members));
    JsonValue::Array elements = ElementsOf(FindMember(edit.Owner, edit.Member.Name));
    elements.push_back(AsElement(edit.Member, owner));
    return edit.Write(JsonValue(std::move(elements)));
}

bool ActOnList(const LogicMemberEdit& edit, std::string_view verb, std::string_view choice)
{
    if (edit.Part.empty())
        return verb == "add" && AddElement(edit);
    const std::optional<PropertyKeyIndex> at = ElementAt(edit);
    if (!at)
        return false;
    JsonValue& list = *FindMember(edit.Owner, edit.Member.Name);
    if (at->Rest.empty() && verb == "remove")
        return DeleteDataArrayElement(list, at->Index) == DataArrayEditResult::Applied;
    if (const int places = MoveVerbPlaces(verb); at->Rest.empty() && places != 0)
        return MoveDataArrayElement(list, at->Index, places) == DataArrayEditResult::Applied;
    return ChangeElement(edit, at->Index, [&](JsonValue& owner, const LogicMembers& members) {
        return ActOnLogicMember(owner, members, at->Rest, verb, choice);
    });
}

JsonValue NoElements(const LogicMemberView&)
{
    return JsonValue(JsonValue::Array{});
}
} // namespace

const LogicMemberRowForm kListRows{ .Form = LogicMemberForm::List, .Rows = ListRows, .Set = SetElement,
                                    .Act = ActOnList, .Starts = NoElements };
