#include "LogicGraphEditorAdapter.h"

#include "PlacedLogicGraph.h"
#include "commands/CommandStack.h"
#include "json/JsonObjectEdit.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/commands/ValueCommand.h"
#include "vocabulary/AuthoredSettingRows.h"

#include <authored/AuthoredDataRead.h>
#include <authored/AuthoredParameterArchive.h>
#include <core/serialization/JsonArchive.h>
#include <ecs/World.h>
#include <logic/graph/LogicGraph.h>

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
constexpr std::string_view kSettings = "settings";
constexpr std::string_view kSettingKey = "settings.";

using GivenSettings = std::vector<AuthoredParameterValue>;

GivenSettings SettingsOn(const World& world, EntityId entity)
{
    const LogicGraph* placed = world.TryGetIfRegistered<LogicGraph>(entity);
    if (placed == nullptr)
        return {};
    const std::span<const AuthoredParameterValue> given = LogicGraphSettingsOf(world, *placed);
    return { given.begin(), given.end() };
}

JsonValue WrittenSettings(const GivenSettings& given)
{
    JsonWriteArchive archive;
    archive.BeginObject(std::string_view{});
    WriteAuthoredParameterValues(archive, kSettings, given);
    archive.End();
    const JsonValue written = archive.TakeValue();
    const JsonValue* settings = FindMember(written, kSettings);
    return settings != nullptr ? *settings : JsonValue();
}

std::optional<GivenSettings> ReadSettings(const JsonValue& written)
{
    GivenSettings given;
    std::string problem;
    if (!written.IsNull() && !CheckAndReadAuthoredData(written, given, problem, "$"))
        return std::nullopt;
    return given;
}

std::vector<AuthoredParameter> DeclaredFor(const EditorComponentInspectorContext& context)
{
    std::optional<LogicGraphInterface> graph = PlacedLogicGraphInterface(
        context.World, std::as_const(context.Scene).GetRegistry().Components, context.Entity);
    return graph ? std::move(graph->Parameters) : std::vector<AuthoredParameter>{};
}

class LogicGraphEditorAdapter final : public IEditorComponentAdapter
{
public:
    ComponentTypeId Type() const override { return ResolveComponentTypeId<LogicGraph>(); }
    bool AuthorsInspectorRows() const override { return true; }
    bool InspectorRowsFollowFields() const override { return true; }

    std::vector<PropertyNode> InspectorNodes(const EditorComponentInspectorContext& context) const override
    {
        const JsonValue given =
            WrittenSettings(SettingsOn(std::as_const(context.Scene).GetRegistry().Components, context.Entity));
        PropertyNode settings = AuthoredSettingsRow(std::string(kSettings), "Settings", "What this one is given.",
                                                    DeclaredFor(context), &given);
        return settings.Children.empty() ? std::vector<PropertyNode>{} : std::vector{ std::move(settings) };
    }

    PropertyEditResult SetInspectorValue(EditorComponentInspectorContext& context, std::string_view key,
                                         std::string_view value) const override
    {
        if (!key.starts_with(kSettingKey))
            return PropertyEditResult::Gone;
        World& world = context.Scene.GetRegistry().Components;
        GivenSettings before = SettingsOn(world, context.Entity);
        const JsonValue given = WrittenSettings(before);
        const std::optional<JsonValue> edited =
            EditedAuthoredSettings(DeclaredFor(context), &given, key.substr(kSettingKey.size()), value);
        std::optional<GivenSettings> after = edited ? ReadSettings(*edited) : std::nullopt;
        if (!after)
            return PropertyEditResult::Refused;
        if (*after == before)
            return PropertyEditResult::Unchanged;
        context.Commands.Execute(MakeEntityValueCommand(
            context.Entity, std::move(before), std::move(*after),
            [](EditorScene& scene, EntityId entity, const GivenSettings& settings) {
                SetLogicGraphSettings(scene.GetRegistry().Components, entity, settings);
            },
            context.Document));
        return PropertyEditResult::Applied;
    }
};
} // namespace

std::unique_ptr<IEditorComponentAdapter> MakeLogicGraphEditorAdapter()
{
    return std::make_unique<LogicGraphEditorAdapter>();
}
