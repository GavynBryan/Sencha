#include "BrushModifierEditorAdapter.h"

#include "authoring/BrushModifierRows.h"
#include "authoring/CleanupGroupProperties.h"
#include "brush/BrushEvaluation.h"
#include "brush/BrushModifier.h"
#include "commands/CommandStack.h"
#include "document/BrushComponents.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/EntityLabel.h"
#include "commands/CompositeCommand.h"
#include "document/commands/RawComponentAddCommand.h"
#include "document/commands/RawComponentEditCommand.h"
#include "document/commands/RawComponentRemoveCommand.h"
#include "document/commands/ValueCommand.h"
#include "properties/PropertyTree.h"
#include "properties/PropertyMoveVerbs.h"
#include "properties/SettingProperties.h"

#include <world/serialization/ComponentSerializerRegistry.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <format>
#include <functional>
#include <optional>
#include <string>
#include <utility>

namespace
{
    // "m2.offset" is modifier 2's field "offset"; "m2" is modifier 2 itself.
    std::optional<PropertyKeyIndex> ParseRowKey(std::string_view key)
    {
        return ParsePropertyKeyIndex(key, "m");
    }

    // What each registered kind is called and does, in kind order: the menu a
    // modifier is added from.
    std::vector<ModifierKindText> KindTexts()
    {
        std::vector<ModifierKindText> texts;
        for (const BrushModifierKindInfo& kind : BrushModifierKinds())
            texts.push_back(std::visit([](const auto& params) { return ModifierText(params); },
                                       kind.MakeDefault().Params));
        return texts;
    }

    std::vector<PropertyNode> FieldsOf(const std::string& prefix, const BrushModifier& modifier)
    {
        std::vector<PropertyNode> fields{ ToggleProperty(prefix + ".enabled", "Enabled", modifier.Enabled) };
        std::vector<PropertyNode> own =
            std::visit([&](const auto& params) { return ModifierFields(prefix, params); }, modifier.Params);
        fields.insert(fields.end(), std::make_move_iterator(own.begin()), std::make_move_iterator(own.end()));
        return fields;
    }

    // Where the stack's Subtract sits. It is always last: entries are added
    // above it and nothing moves below it.
    // What an enabled Subtract row says about its cuts: how many brushes it
    // cuts, and the first cut it spoils.
    void AppendCutNotes(const EditorComponentInspectorContext& context, const std::string& prefix,
                        std::vector<PropertyNode>& notes)
    {
        // An Inner cutter opens rooms; an outward one cuts solids.
        const BrushRecord* record = context.Scene.TryGetBrushRecord(context.Entity);
        const bool opens = record != nullptr && record->FacesInward;
        const std::vector<EntityId> reached = context.Scene.Cuts().TargetsOf(context.Entity);
        const std::size_t targets = reached.size();
        notes.push_back(NoteProperty(prefix + ".cuts", opens ? "Opens" : "Cuts",
                                     targets == 0   ? std::string(opens ? "No room it touches" : "No closed solid it overlaps")
                                     : targets == 1 ? std::string("1 brush")
                                                    : std::format("{} brushes", targets)));
        std::size_t spoiled = 0;
        std::string first;
        context.Scene.Cuts().ForEachProblem([&](EntityId brush, const BrushCutReport& report) {
            const std::span<const EntityId> culprits = BrushCutReportCulprits(report);
            if (std::ranges::find(culprits, context.Entity) == culprits.end())
                return;
            if (spoiled++ == 0)
                first = EntityLabel(context.Document, brush) + " " + BrushCutPreviewText(report);
        });
        if (spoiled > 0)
            notes.push_back(NoteProperty(prefix + ".problem", opens ? "Not opened" : "Not cut",
                                         spoiled == 1 ? first : std::format("{} (and {} more)", first, spoiled - 1)));

        // Apply flattens each brush it bakes, so a stack there goes with it.
        std::size_t stacked = 0;
        std::string firstStacked;
        for (EntityId target : reached)
            if (const BrushModifierStack* stack = context.Scene.TryGetBrushModifiers(target);
                stack != nullptr && !stack->empty() && stacked++ == 0)
                firstStacked = EntityLabel(context.Document, target);
        if (stacked > 0)
            notes.push_back(NoteProperty(prefix + ".apply", "Apply",
                                         stacked == 1 ? std::format("also bakes {}'s modifiers", firstStacked)
                                                      : std::format("also bakes the modifiers of {} and {} more",
                                                                    firstStacked, stacked - 1)));
    }

    // `value` written into one field of `modifier`; false when it is not a
    // value that field can hold.
    bool SetField(BrushModifier& modifier, std::string_view field, std::string_view value)
    {
        if (field == "enabled")
        {
            const std::optional<bool> on = ParseToggle(value);
            if (on.has_value())
                modifier.Enabled = *on;
            return on.has_value();
        }
        return std::visit([&](auto& params) { return SetModifierField(params, field, value); }, modifier.Params);
    }

    constexpr std::array<std::string_view, 4> kCollisionChoices = { "As drawn", "Box", "Hull", "None" };

    BrushCookSettings CookSettingsOf(const EditorComponentInspectorContext& context, EntityId entity)
    {
        const BrushCookSettings* settings =
            context.Scene.GetRegistry().Components.TryGetIfRegistered<BrushCookSettings>(entity);
        return settings != nullptr ? *settings : BrushCookSettings{};
    }

    std::string CleanupText(const BrushCookSettings& settings, const EditorDocument& document)
    {
        switch (settings.Cleanup)
        {
        case BrushCleanup::Main: return "Main";
        case BrushCleanup::Detail: return "Detail";
        case BrushCleanup::None: return "None";
        case BrushCleanup::Group: break;
        }
        const CleanupGroup* group = document.FindCleanupGroup(settings.Group);
        return group != nullptr ? group->Name : "Missing group";
    }

    // One row over every holder: their common value, or mixed.
    PropertyNode SharedRow(PropertyNode row, const std::vector<std::string>& values)
    {
        row.Mixed = std::ranges::adjacent_find(values, std::ranges::not_equal_to{}) != values.end();
        row.Value = row.Mixed ? std::string{} : values.front();
        return row;
    }

    std::vector<std::byte> BytesOf(const BrushCookSettings& settings)
    {
        std::vector<std::byte> bytes(sizeof(BrushCookSettings));
        std::memcpy(bytes.data(), &settings, sizeof(BrushCookSettings));
        return bytes;
    }

    // The settings `holder` takes from `before`, written as the component: added,
    // edited, or removed when they are the defaults a brush has without one.
    std::unique_ptr<ICommand> SetCookSettings(EditorComponentInspectorContext& context, EntityId holder,
                                              const BrushCookSettings& before, const BrushCookSettings& after)
    {
        World& world = context.Scene.GetRegistry().Components;
        const ComponentId id = world.GetComponentId<BrushCookSettings>();
        const bool held = world.HasComponent<BrushCookSettings>(holder);
        if (after == BrushCookSettings{})
        {
            IComponentSerializer* serializer =
                EditorSceneSerializers().FindByType(ResolveComponentTypeId<BrushCookSettings>());
            return held && serializer != nullptr ? std::make_unique<RawComponentRemoveCommand>(
                                                       holder, *serializer, context.Scene, context.Document)
                                                 : nullptr;
        }
        if (held)
            return std::make_unique<RawComponentEditCommand>(holder, id, BytesOf(before), BytesOf(after),
                                                             context.Scene, context.Document);
        return std::make_unique<RawComponentAddCommand>(holder, id, BytesOf(after), context.Scene, context.Document);
    }

    class BrushModifierEditorAdapter final : public IEditorComponentAdapter
    {
    public:
        [[nodiscard]] ComponentTypeId Type() const override
        {
            return ResolveComponentTypeId<BrushComponent>();
        }

        bool AuthorsInspectorRows() const override { return true; }

        std::span<const std::string_view> Actions() const override
        {
            static constexpr std::array<std::string_view, 4> kActions = { "brush.apply_cut", "brush.bake",
                                                                         "brush.export", "brush.normals" };
            return kActions;
        }

        std::vector<PropertyNode> InspectorNodes(const EditorComponentInspectorContext& context) const override
        {
            const BrushComponent* brush = context.Scene.TryGetBrush(context.Entity);
            const BrushModifierStack* stack = context.Scene.TryGetBrushModifiers(context.Entity);
            if (brush == nullptr || stack == nullptr)
                return {};

            std::optional<std::uint32_t> failed;
            bool overHardLimit = false;
            if (const BrushEvaluated* evaluated = context.Scene.TryGetBrushPieces(context.Entity);
                evaluated != nullptr && evaluated->Status != BrushEvaluationStatus::Ok)
            {
                failed = evaluated->FailedModifier;
                // Projected from the stack's factors, not from a second
                // evaluation under the cook policy.
                overHardLimit = BrushProjectedPieceCount(*stack) > BrushEvaluationPolicy::kHardPieceLimit;
            }

            PropertyNode modifiers;
            modifiers.Key = "stack";
            modifiers.Descriptor.Kind = PropertyKind::Group;
            modifiers.Descriptor.Label = "Modifiers";
            PropertyVerb add{ .Id = "add", .Label = "Add Modifier" };
            for (const ModifierKindText& kind : KindTexts())
            {
                add.Choices.emplace_back(kind.Label);
                add.ChoiceNotes.emplace_back(kind.Description);
            }
            modifiers.Descriptor.Verbs.push_back(std::move(add));
            const std::optional<std::size_t> subtract = BrushSubtractIndex(*stack);
            const std::size_t movable = subtract.has_value() ? *subtract : stack->size();
            for (std::size_t i = 0; i < stack->size(); ++i)
            {
                const BrushModifier& modifier = (*stack)[i];
                const std::string prefix = "m" + std::to_string(i);
                PropertyNode row;
                row.Key = prefix;
                row.Descriptor.Kind = PropertyKind::Group;
                row.Descriptor.Label = std::visit(
                    [](const auto& params) {
                        return std::string(ModifierText(params).Label) + "  " + ModifierSummary(params);
                    },
                    modifier.Params);
                if (i < movable)
                    AppendMoveVerbs(row.Descriptor.Verbs, i, movable);
                row.Descriptor.Verbs.push_back({ .Id = "remove", .Label = "Remove", .Removes = true });
                row.Children = FieldsOf(prefix, modifier);
                if (i == subtract && modifier.Enabled)
                    AppendCutNotes(context, prefix, row.Children);
                if (failed == i)
                    row.Children.push_back(NoteProperty(prefix + ".failed", "Not shown",
                                                overHardLimit ? "Exceeds the piece limit: the level will not cook."
                                                              : "Exceeds the preview piece budget."));
                modifiers.Children.push_back(std::move(row));
            }
            std::vector<PropertyNode> rows;
            rows.push_back(std::move(modifiers));
            return rows;
        }

        PropertyEditResult SetInspectorValue(EditorComponentInspectorContext& context, std::string_view key,
                                             std::string_view value) const override
        {
            const BrushModifierStack* stored = context.Scene.TryGetBrushModifiers(context.Entity);
            const std::optional<PropertyKeyIndex> row = ParseRowKey(key);
            if (stored == nullptr || !row.has_value() || row->Index >= stored->size())
                return PropertyEditResult::Gone;
            BrushModifierStack edited = *stored;
            if (!SetField(edited[row->Index], row->Rest, value))
                return PropertyEditResult::Refused;
            return Commit(context, *stored, std::move(edited));
        }

        std::vector<ComponentTypeId> PresentedComponents() const override
        {
            return { ResolveComponentTypeId<BrushCookSettings>() };
        }

        // How the brushes cook besides their shape (BrushCookSettings): a volume
        // cooks no geometry, so a selection holding one shows none of it.
        std::vector<PropertyNode> SharedInspectorNodes(const EditorComponentInspectorContext& context,
                                                       std::span<const EntityId> holders) const override
        {
            if (std::ranges::any_of(holders, [&](EntityId e) { return context.Scene.RoleOf(e) != BrushRole::Solid; }))
                return {};
            const CleanupGroups& groups = context.Document.GetCleanupGroups();
            std::vector<std::string> cleanup, collision, visible;
            for (const EntityId holder : holders)
            {
                const BrushCookSettings settings = CookSettingsOf(context, holder);
                cleanup.push_back(CleanupText(settings, context.Document));
                collision.emplace_back(kCollisionChoices[static_cast<std::size_t>(settings.Collision)]);
                visible.emplace_back(settings.VisibleInGame ? "true" : "false");
            }

            PropertyNode cleanupRow = TextProperty("cleanup", "Cleanup", {},
                                                   "Which brushes it cleans with when cooked: Main with Main, Detail "
                                                   "with Detail and fitted to Main, a group with its own members, "
                                                   "None with nothing");
            cleanupRow.Descriptor.Kind = PropertyKind::Choice;
            cleanupRow.Descriptor.Choices = { "Main", "Detail" };
            for (const CleanupGroup& group : groups.Groups)
                cleanupRow.Descriptor.Choices.push_back(group.Name);
            cleanupRow.Descriptor.Choices.emplace_back("None");
            cleanupRow.Descriptor.Choices.emplace_back(kNewCleanupGroupChoice);

            std::vector<PropertyNode> rows;
            rows.push_back(SharedRow(std::move(cleanupRow), cleanup));
            rows.push_back(SharedRow(ChoiceProperty("collision", "Collision", kCollisionChoices, 0,
                                                    "What it collides as in the game"),
                                     collision));
            rows.push_back(SharedRow(ToggleProperty("visible", "Visible in game", true,
                                                    "Off, it only collides and guides navigation: a clip brush"),
                                     visible));
            if (holders.size() == 1)
            {
                const BrushCookSettings settings = CookSettingsOf(context, holders.front());
                const BrushRecord* record = context.Scene.TryGetBrushRecord(holders.front());
                const bool shaped =
                    settings.Collision == BrushCollision::Box || settings.Collision == BrushCollision::Hull;
                if (shaped && record != nullptr && (record->FacesInward || !BrushIsClosed(record->Mesh)))
                    rows.push_back(NoteProperty("collision_note", "Collides as drawn",
                                                "A Box or Hull needs a closed brush facing outward"));
                if (!settings.VisibleInGame && settings.Collision == BrushCollision::None)
                    rows.push_back(NoteProperty("cook_note", "Cooks to nothing",
                                                "Neither drawn nor colliding in the game"));
            }
            return rows;
        }

        SharedInspectorEdit EditSharedInspector(EditorComponentInspectorContext& context,
                                                std::span<const EntityId> holders, std::string_view key,
                                                std::string_view value) const override
        {
            const CleanupGroups& groups = context.Document.GetCleanupGroups();
            std::vector<std::unique_ptr<ICommand>> commands;
            std::function<void(BrushCookSettings&)> apply;
            if (key == "cleanup" && value == kNewCleanupGroupChoice)
            {
                CleanupGroups grown = groups;
                const CleanupGroupId id = grown.NextId();
                grown.Groups.push_back(CleanupGroup{ id, grown.UnusedName(), true });
                commands.push_back(MakeSetCleanupGroupsCommand(groups, std::move(grown), context.Document));
                apply = [id](BrushCookSettings& s) { s.Cleanup = BrushCleanup::Group, s.Group = id; };
            }
            else if (key == "cleanup")
            {
                const CleanupGroup* group = groups.FindByName(value);
                const std::optional<BrushCleanup> mode = value == "Main"     ? std::optional(BrushCleanup::Main)
                                                       : value == "Detail" ? std::optional(BrushCleanup::Detail)
                                                       : value == "None"   ? std::optional(BrushCleanup::None)
                                                       : group != nullptr  ? std::optional(BrushCleanup::Group)
                                                                           : std::nullopt;
                if (!mode.has_value())
                    return { PropertyEditResult::Refused, nullptr };
                const CleanupGroupId id = group != nullptr && *mode == BrushCleanup::Group ? group->Id : CleanupGroupId{};
                apply = [mode, id](BrushCookSettings& s) { s.Cleanup = *mode, s.Group = id; };
            }
            else if (key == "collision")
            {
                const std::optional<std::size_t> choice = ParseChoice(value, kCollisionChoices);
                if (!choice.has_value())
                    return { PropertyEditResult::Refused, nullptr };
                apply = [choice](BrushCookSettings& s) { s.Collision = static_cast<BrushCollision>(*choice); };
            }
            else if (key == "visible")
            {
                const std::optional<bool> on = ParseToggle(value);
                if (!on.has_value())
                    return { PropertyEditResult::Refused, nullptr };
                apply = [on](BrushCookSettings& s) { s.VisibleInGame = *on; };
            }
            else
                return {};

            bool changed = false;
            for (const EntityId holder : holders)
            {
                const BrushCookSettings before = CookSettingsOf(context, holder);
                BrushCookSettings after = before;
                apply(after);
                if (after == before)
                    continue;
                changed = true;
                if (std::unique_ptr<ICommand> command = SetCookSettings(context, holder, before, after))
                    commands.push_back(std::move(command));
            }
            if (!changed)
                return { PropertyEditResult::Unchanged, nullptr };
            return { PropertyEditResult::Applied, std::make_unique<CompositeCommand>(std::move(commands)) };
        }

        PropertyEditResult ActInspector(EditorComponentInspectorContext& context, std::string_view key,
                                        std::string_view verb, std::string_view choice) const override
        {
            const BrushModifierStack* stored = context.Scene.TryGetBrushModifiers(context.Entity);
            if (stored == nullptr)
                return PropertyEditResult::Gone;
            BrushModifierStack edited = *stored;
            if (key == "stack" && verb == "add")
            {
                const std::vector<ModifierKindText> kinds = KindTexts();
                const auto kind = std::ranges::find(kinds, choice, &ModifierKindText::Label);
                if (kind == kinds.end())
                    return PropertyEditResult::Refused;
                BrushModifier added = BrushModifierKinds()[static_cast<std::size_t>(kind - kinds.begin())].MakeDefault();
                const std::optional<std::size_t> subtract = BrushSubtractIndex(edited);
                if (subtract.has_value() && std::holds_alternative<SubtractModifier>(added.Params))
                    return PropertyEditResult::Refused; // one Subtract per stack
                edited.insert(edited.begin() + static_cast<std::ptrdiff_t>(subtract.value_or(edited.size())),
                              std::move(added));
                return Commit(context, *stored, std::move(edited));
            }
            const std::optional<PropertyKeyIndex> row = ParseRowKey(key);
            if (!row.has_value() || row->Index >= edited.size())
                return PropertyEditResult::Gone;
            const auto at = static_cast<std::ptrdiff_t>(row->Index);
            const std::ptrdiff_t to = at + MoveVerbPlaces(verb);
            const auto movable = static_cast<std::ptrdiff_t>(BrushSubtractIndex(edited).value_or(edited.size()));
            if (verb == "remove")
                edited.erase(edited.begin() + at);
            else if (to != at && at < movable && to >= 0 && to < movable)
                std::swap(edited[row->Index], edited[static_cast<std::size_t>(to)]);
            else
                return PropertyEditResult::Refused;
            return Commit(context, *stored, std::move(edited));
        }

    private:
        static PropertyEditResult Commit(EditorComponentInspectorContext& context, BrushModifierStack before,
                                         BrushModifierStack after)
        {
            context.Commands.Execute(MakeEditBrushModifiersCommand(
                context.Entity, std::move(before), std::move(after), context.Scene, context.Document));
            return PropertyEditResult::Applied;
        }
    };
}

std::unique_ptr<IEditorComponentAdapter> MakeBrushModifierEditorAdapter()
{
    return std::make_unique<BrushModifierEditorAdapter>();
}
