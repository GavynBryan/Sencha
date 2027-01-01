#pragma once

#include "authoring/ComponentBaselines.h"
#include "document/tools/EntityPickTool.h"
#include "properties/AssetCandidates.h"
#include "properties/PropertySource.h"

#include <ecs/ComponentId.h>
#include <ecs/ComponentTypeId.h>
#include <ecs/EntityId.h>

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

class CommandStack;
class EditorDocument;
struct ICommand;
class EditorComponentAdapterRegistry;
class IEditorComponentAdapter;
class SelectionService;
class WorldDocument;
struct EditorComponentInspectorContext;
struct EntityReferenceFilter;
struct IComponentSerializer;
struct RuntimeField;

//=============================================================================
// ComponentPropertySource
// The selected entities' components as properties, walked from the serializer
// registry so any component is edited without naming its type. Its keys and
// multi-selection rules are in editor/ARCHITECTURE.md (`authoring/`).
//=============================================================================
class ComponentPropertySource final : public IPropertySource
{
public:
    ComponentPropertySource(WorldDocument& world,
                            SelectionService& selection,
                            CommandStack& commands,
                            const EditorComponentAdapterRegistry& adapters);
    ~ComponentPropertySource() override;

    ComponentPropertySource(const ComponentPropertySource&) = delete;
    ComponentPropertySource& operator=(const ComponentPropertySource&) = delete;

    // The primary selected entity; invalid with nothing selected.
    [[nodiscard]] EntityId Entity() const;
    // Every selected entity whose components these are, the primary first;
    // empty unless the primary is an entity.
    [[nodiscard]] std::vector<EntityId> Entities() const;

    // Components presented somewhere other than this list -- an identity in a
    // title -- left out of it; still edited here by key.
    void ShowElsewhere(std::vector<ComponentTypeId> types);
    // The key a field of a component is edited by, or empty if no registered
    // component has it.
    [[nodiscard]] std::string KeyOf(ComponentTypeId type, std::string_view field) const;
    // The same for a property a component's adapter authors.
    [[nodiscard]] std::string AdapterKeyOf(ComponentTypeId type, std::string_view property) const;

    // Whether the field is one the component's sheet shows on this entity.
    [[nodiscard]] bool ShowsField(EntityId entity, ComponentTypeId type, std::string_view field) const;

    // How a reference is set by clicking its target in a view, for a host that has views.
    using PointAtEntity = std::function<bool(EntityPick)>;
    void PointWith(PointAtEntity point) { Point = std::move(point); }

    [[nodiscard]] std::vector<PropertyNode> Nodes() const override;
    bool BeginEdit(std::string_view key) override;
    PropertyEditResult PreviewEdit(std::string_view key, std::string_view value) override;
    PropertyEditResult CommitEdit(std::string_view key, std::string_view value) override;
    void CancelEdit(std::string_view key) override;
    PropertyEditResult PreviewEditBy(std::string_view key, double delta) override;
    PropertyEditResult CommitEditBy(std::string_view key, double delta) override;
    // A component's "remove", "spread" (to the selected entities without it)
    // and "reset", an overridden field's "reset", a removed one's "restore",
    // "add" on "components" with the component to add, or an adapter's verb.
    PropertyEditResult Act(std::string_view key, std::string_view verb, std::string_view choice) override;

    // The byte edit staged by whichever presentation began it, ended from
    // outside: what the workspace's lifecycle (Escape, save, teardown) asks.
    [[nodiscard]] bool HasOpenEdit() const { return Phase != EditPhase::Idle; }
    void CommitOpenEdit();
    void CancelOpenEdit() { CancelEdit(EditingKey); }

    // What an asset property may be set to: stable, sorted, narrowed to the
    // data subtype the field accepts. Scans the project, so ask when a picker
    // opens rather than every frame.
    [[nodiscard]] std::vector<AssetCandidate> AssetChoices(std::string_view key) const;
    // The same, as the paths an edit takes.
    [[nodiscard]] std::vector<std::string> Candidates(std::string_view key) const override;
    // What an entity-reference property may name: any entity for a component's own
    // field, and what its filter admits for an adapter's.
    [[nodiscard]] std::vector<EntityReferenceChoice> ReferenceChoices(std::string_view key) const override;

private:
    struct Field
    {
        const IComponentSerializer* Serializer = nullptr;
        ComponentId Component = InvalidComponentId;
        const RuntimeField* Leaf = nullptr;
        std::size_t Slot = 0;
        std::optional<std::size_t> Element;
    };
    // How an edit writes one holder's bytes, from what they held when it began.
    using Writer = std::function<bool(const Field&, std::byte*)>;

    [[nodiscard]] std::optional<Field> Resolve(std::string_view key) const;
    // An adapter's property: the adapter, the one holder it edits, and the key
    // within the component.
    struct AdapterProperty
    {
        const IEditorComponentAdapter* Adapter = nullptr;
        EntityId Holder;
        std::string_view Key;
    };
    [[nodiscard]] AdapterProperty AdapterPropertyOf(std::string_view key) const;
    // What a property holds when it is an entity reference, a field's or an adapter's.
    [[nodiscard]] std::optional<std::string> ReferenceValue(std::string_view key) const;
    [[nodiscard]] std::optional<EntityReferenceFilter> ReferenceFilterOf(std::string_view key) const;
    // What the component's adapter says of a plain field, or any entity.
    [[nodiscard]] EntityReferenceFilter FieldReferenceFilter(const Field& field) const;
    // A reference cleared, its target selected, or a new target asked for from the views.
    [[nodiscard]] PropertyEditResult ActOnReference(std::string_view key, std::string_view value,
                                                    std::string_view verb);
    [[nodiscard]] bool PointAt(std::string_view key);
    [[nodiscard]] EditorComponentInspectorContext InspectorContext(EntityId entity) const;
    // The adapter's rows among the field rows, and without those that say nothing.
    void FitRows(PropertyNode& group, const IEditorComponentAdapter& adapter, std::span<const EntityId> holders) const;
    // The selected entities holding the component an adapter key names.
    [[nodiscard]] std::vector<EntityId> Holders(std::string_view adapterKey) const;
    // The one selected entity holding it, or invalid: an adapter's own rows
    // edit one object at a time.
    [[nodiscard]] EntityId SoleHolder(std::string_view adapterKey) const;
    // Whether an adapter key names one of its shared rows, which edit every holder.
    [[nodiscard]] bool IsSharedRow(const AdapterProperty& property, std::span<const EntityId> holders) const;
    // Where a component, or one of its fields, comes from for an object a source supplies, and the way back to it.
    void MarkSource(PropertyNode& group, IComponentSerializer& serializer, std::span<const EntityId> holders) const;
    void MarkSource(PropertyNode& shown, IComponentSerializer& serializer, const RuntimeField& field,
                    std::span<const EntityId> holders) const;
    [[nodiscard]] PropertyEditResult ActOnComponents(const std::vector<EntityId>& entities, std::string_view key,
                                                     std::string_view verb, std::string_view choice);
    // What this scene did to the components no row shows: changed one shown elsewhere, or removed it.
    void AppendUnshownChanges(std::vector<PropertyNode>& nodes, EntityId entity) const;
    [[nodiscard]] bool IsShownElsewhere(ComponentTypeId type) const;
    [[nodiscard]] PropertyEditResult UndoUnshownChange(std::span<const EntityId> entities, std::string_view key);
    // One field, or the whole component when there is none.
    [[nodiscard]] PropertyEditResult ResetToSource(std::span<const EntityId> holders, IComponentSerializer& serializer,
                                                   const RuntimeField* field);
    [[nodiscard]] PropertyEditResult CommitAsset(const Field& field, std::string_view path);
    [[nodiscard]] bool Write(const Field& field, std::string_view value, std::byte* component) const;
    PropertyEditResult Stage(std::string_view key, const Writer& write);
    PropertyEditResult Finish(std::string_view key, const Writer& write);
    // The open edit ended with each holder at `afters`, as one step.
    PropertyEditResult Conclude(std::vector<std::vector<std::byte>> afters);
    // The commands as one step: nothing, one, or several together.
    PropertyEditResult Run(std::vector<std::unique_ptr<ICommand>> commands);
    void RestoreBefore();

    // The one byte edit open, if any: whose component it is, and the bytes
    // each holder had when the edit began.
    enum class EditPhase : std::uint8_t { Idle, Armed, Previewing };
    struct Held
    {
        EntityId Entity;
        std::vector<std::byte> Before;
    };

    WorldDocument& WorldDoc;
    SelectionService& Selection;
    CommandStack& Commands;
    const EditorComponentAdapterRegistry& Adapters;

    std::vector<ComponentTypeId> ShownElsewhere;
    PointAtEntity Point;

    EditPhase Phase = EditPhase::Idle;
    std::string EditingKey;
    ComponentId EditingComponent = InvalidComponentId;
    // Where the held bytes live: the focus document when the edit began.
    EditorDocument* EditingDocument = nullptr;
    std::vector<Held> Holding;

    mutable ComponentBaselines Baselines;
};
