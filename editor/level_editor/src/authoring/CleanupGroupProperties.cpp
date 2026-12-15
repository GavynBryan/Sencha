#include "authoring/CleanupGroupProperties.h"

#include "document/BrushComponents.h"
#include "document/EditorDocument.h"
#include "document/commands/ValueCommand.h"
#include "properties/SettingProperties.h"

#include <commands/CommandStack.h>
#include <core/text/ValueText.h>

#include <algorithm>
#include <charconv>
#include <format>
#include <string>

namespace
{
constexpr std::string_view kList = "cleanup_groups";

// "cleanup_groups.g3.name" is group 3's name; "cleanup_groups.g3" the group.
struct RowKey
{
    CleanupGroupId Group;
    std::string_view Field;
};

std::optional<RowKey> ParseKey(std::string_view key)
{
    const std::string prefix = std::string(kList) + ".g";
    if (!key.starts_with(prefix))
        return std::nullopt;
    const std::string_view rest = key.substr(prefix.size());
    std::uint32_t id = 0;
    const auto [end, error] = std::from_chars(rest.data(), rest.data() + rest.size(), id);
    if (error != std::errc{} || id == 0)
        return std::nullopt;
    std::string_view field = rest.substr(static_cast<std::size_t>(end - rest.data()));
    if (!field.empty() && field.front() != '.')
        return std::nullopt;
    if (!field.empty())
        field.remove_prefix(1);
    return RowKey{ CleanupGroupId{ id }, field };
}

std::string GroupKey(CleanupGroupId id)
{
    return std::format("{}.g{}", kList, id.Value);
}

std::size_t BrushesNaming(const EditorDocument& document, CleanupGroupId id)
{
    const EditorScene& scene = document.GetScene();
    const World& world = scene.GetRegistry().Components;
    return static_cast<std::size_t>(std::ranges::count_if(scene.GetAllEntities(), [&](EntityId entity) {
        const BrushCookSettings* settings = world.TryGetIfRegistered<BrushCookSettings>(entity);
        return settings != nullptr && settings->Cleanup == BrushCleanup::Group && settings->Group == id;
    }));
}
} // namespace

PropertyNode CleanupGroupProperties(const EditorDocument& document)
{
    PropertyNode list = GroupProperty(std::string(kList), "Cleanup groups");
    list.Descriptor.Tooltip = "Brushes in one group clean each other when cooked and leave every other group alone.";
    list.Descriptor.Verbs.push_back({ .Id = "add", .Label = "Add Group" });
    for (const CleanupGroup& group : document.GetCleanupGroups().Groups)
    {
        const std::string key = GroupKey(group.Id);
        PropertyNode row = GroupProperty(key, group.Name);
        row.Children.push_back(TextProperty(key + ".name", "Name", group.Name));
        row.Children.push_back(ToggleProperty(key + ".trims", "Trims against Main", group.TrimsAgainstMain,
                                              "On, its brushes fit themselves to Main as Detail does; off, Main "
                                              "and the group ignore each other"));
        if (const std::size_t users = BrushesNaming(document, group.Id); users > 0)
            row.Children.push_back(NoteProperty(key + ".users", "Used by",
                                                users == 1 ? std::string("1 brush") : std::format("{} brushes", users)));
        else
            row.Descriptor.Verbs.push_back({ .Id = "remove", .Label = "Remove Group", .Removes = true });
        list.Children.push_back(std::move(row));
    }
    return list;
}

bool IsCleanupGroupKey(std::string_view key)
{
    return key == kList || ParseKey(key).has_value();
}

std::optional<CleanupGroups> EditCleanupGroups(const CleanupGroups& groups, std::string_view key,
                                               std::string_view value)
{
    const std::optional<RowKey> row = ParseKey(key);
    if (!row.has_value() || groups.Find(row->Group) == nullptr)
        return std::nullopt;
    CleanupGroups edited = groups;
    CleanupGroup& group = *std::ranges::find(edited.Groups, row->Group, &CleanupGroup::Id);
    if (row->Field == "name")
    {
        const CleanupGroup* named = groups.FindByName(value);
        if (value.empty() || IsBuiltInCleanupChoice(value) || (named != nullptr && named->Id != row->Group))
            return std::nullopt;
        group.Name = std::string(value);
        return edited;
    }
    if (row->Field == "trims")
    {
        const std::optional<bool> on = ParseToggle(value);
        if (!on.has_value())
            return std::nullopt;
        group.TrimsAgainstMain = *on;
        return edited;
    }
    return std::nullopt;
}

std::optional<CleanupGroups> ActOnCleanupGroups(const EditorDocument& document, std::string_view key,
                                                std::string_view verb)
{
    CleanupGroups edited = document.GetCleanupGroups();
    if (key == kList && verb == "add")
    {
        edited.Groups.push_back(CleanupGroup{ edited.NextId(), edited.UnusedName(), true });
        return edited;
    }
    const std::optional<RowKey> row = ParseKey(key);
    if (verb != "remove" || !row.has_value() || !row->Field.empty() || edited.Find(row->Group) == nullptr
        || BrushesNaming(document, row->Group) > 0)
        return std::nullopt;
    std::erase_if(edited.Groups, [&](const CleanupGroup& group) { return group.Id == row->Group; });
    return edited;
}

PropertyEditResult ApplyCleanupGroups(EditorDocument& document, CommandStack& commands,
                                      const std::optional<CleanupGroups>& edited)
{
    if (!edited.has_value())
        return PropertyEditResult::Refused;
    if (*edited == document.GetCleanupGroups())
        return PropertyEditResult::Unchanged;
    commands.Execute(MakeSetCleanupGroupsCommand(document.GetCleanupGroups(), *edited, document));
    return PropertyEditResult::Applied;
}
