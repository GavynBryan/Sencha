#pragma once

#include "authoring/EntityMarkers.h"
#include "commands/ICommand.h"
#include "authoring/EntityReferences.h"
#include "handles/ValueHandles.h"
#include "interaction/IValueEditTransaction.h"
#include "overlay/EditorOverlayState.h"
#include "properties/PropertySource.h"
#include <graphics/vulkan/ColoredVertexPipelines.h>
#include "render/EditorWideLinePipeline.h"

#include <ecs/ComponentTypeId.h>
#include <ecs/EntityId.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/Ray3d.h>
#include <math/geometry/3d/Transform3d.h>

#include <cstddef>
#include <cstring>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <vector>

#include "selection/SelectableRef.h"

class CommandStack;
class EditorDocument;
class EditorScene;
class SelectionService;
class WorldDocument;
struct GridSettings;
struct EditorViewport;

struct AabbEditTarget
{
    Transform3f LocalToWorld;
    Aabb3d Value;
    std::function<std::unique_ptr<IValueEditTransaction<Aabb3d>>()> BeginEdit;
};

struct RectangleEditValue
{
    // Offset from the rectangle's center at the start of the edit, expressed
    // in its local right/up basis.
    Vec2d CenterOffset;
    Vec2d HalfExtents;
};

struct RectEditTarget
{
    Transform3f LocalToWorld;
    Vec2d HalfExtents;
    std::function<std::unique_ptr<IValueEditTransaction<RectangleEditValue>>()> BeginEdit;
};

// Where a dragged point is, in the world.
struct DraggedPoint
{
    Vec3d Place;
    bool Alone = false; // what would come along with it stays
};

struct PointEditTarget
{
    Vec3d World;
    float Pixels = 0.0f; // how large its handle is
    std::function<std::unique_ptr<IValueEditTransaction<DraggedPoint>>()> BeginEdit;
    // A click on it with Ctrl; none for one that cannot go.
    std::function<void()> Remove;
};

// A line picked by how near the pointer is to it on screen, and ahead of what lies behind.
struct EditorPickLine
{
    EntityId Entity;
    Vec3d From;
    Vec3d To;
};

struct EditorPickProxy
{
    enum class Kind : uint8_t { Rectangle };
    Kind Shape = Kind::Rectangle;
    EntityId Entity;
    Transform3f LocalToWorld;
    Vec2d HalfExtents;
};


struct ViewportAffordanceOutput
{
    std::vector<EditorLineSegment> Lines;
    std::vector<ColoredVertex> FillTriangles;
    std::vector<LabelRequest> Labels;
    std::vector<EditorPickProxy> PickProxies;
    std::vector<EditorMarker> Markers;
    std::vector<AabbEditTarget> Aabbs;
    std::vector<RectEditTarget> Rectangles;
    std::vector<PointEditTarget> Points;
    std::vector<EditorPickLine> PickLines;

    [[nodiscard]] bool HasEditTargets() const { return !Aabbs.empty() || !Rectangles.empty() || !Points.empty(); }
    void DropEditTargets()
    {
        Aabbs.clear();
        Rectangles.clear();
        Points.clear();
    }
};

struct EditorComponentContext
{
    WorldDocument& World;
    EditorDocument& Document;
    EditorScene& Scene;
    CommandStack& Commands;
    EntityId Entity;
    Transform3f Transform;
    bool Selected = false;
    // The selected entity's field whose knob the pointer is on or drags, else empty.
    std::string_view PointedField{};
    // Whether its points can be dragged now: in Resize, and with a tool that draws it.
    bool PointsInReach = false;
};

// What an edit of a shared inspector row makes of every holder at once.
struct SharedInspectorEdit
{
    PropertyEditResult        Result = PropertyEditResult::Gone;
    std::unique_ptr<ICommand> Command; // set when Result is Applied
};

struct EditorComponentInspectorContext
{
    WorldDocument& World;
    EditorDocument& Document;
    EditorScene& Scene;
    SelectionService& Selection;
    CommandStack& Commands;
    EntityId Entity;

    // The entity in its document: an id alone repeats across zone documents.
    [[nodiscard]] SelectableRef Ref() const;
};

class IEditorComponentAdapter
{
public:
    [[nodiscard]] virtual ComponentTypeId Type() const = 0;

    // Viewport affordances for one entity carrying this component.
    //
    // The two below travel together. The affordance pass runs several times a
    // frame across every visible entity, so an adapter with nothing to draw
    // there has to be kept out of that loop rather than cost a component lookup
    // per entity to discover it. Overriding BuildViewport without
    // AuthorsViewportAffordances is affordances that never draw; the reverse is
    // the wasted work this exists to avoid.
    [[nodiscard]] virtual bool AuthorsViewportAffordances() const { return false; }
    virtual void BuildViewport(const EditorComponentContext&,
                               ViewportAffordanceOutput&) const {}

    // Handles this component puts on the one entity selected, in a shape its
    // fields alone do not give; keys are the adapter's own.
    [[nodiscard]] virtual std::vector<ValueHandle> Handles(const EditorComponentContext&) const { return {}; }

    // This component's properties, in place of the generic field-driven ones,
    // keyed within the component: what each holds, what it can be set to, and
    // the verbs that add, remove or reorder what it lists. Set and act are one
    // command each.
    [[nodiscard]] virtual bool AuthorsInspectorRows() const { return false; }
    // The rows come after the component's own field rows rather than in place
    // of them: what the schema holds is edited as every component's is, and
    // the adapter adds what no field can say. A row keyed by a field's name
    // stands where that field's would.
    [[nodiscard]] virtual bool InspectorRowsFollowFields() const { return false; }
    // Whether the field says anything as the entity's other values stand: a
    // field row, and a handle on the object, is left out when it does not.
    [[nodiscard]] virtual bool ShowsField(const EditorComponentInspectorContext&, std::string_view /*field*/) const
    {
        return true;
    }
    [[nodiscard]] virtual std::vector<PropertyNode> InspectorNodes(const EditorComponentInspectorContext&) const
    {
        return {};
    }
    // Rows shown however many holders are selected: a value they disagree on
    // shows mixed, and an edit is one command over all of them. `context` is
    // the first holder's; keys are apart from InspectorNodes' own.
    [[nodiscard]] virtual std::vector<PropertyNode> SharedInspectorNodes(const EditorComponentInspectorContext&,
                                                                         std::span<const EntityId> /*holders*/) const
    {
        return {};
    }
    [[nodiscard]] virtual SharedInspectorEdit EditSharedInspector(EditorComponentInspectorContext&,
                                                                  std::span<const EntityId> /*holders*/,
                                                                  std::string_view /*key*/,
                                                                  std::string_view /*value*/) const
    {
        return {};
    }
    // Components whose state this adapter's rows show and edit: they get no
    // group of their own and are not offered to add.
    [[nodiscard]] virtual std::vector<ComponentTypeId> PresentedComponents() const { return {}; }
    // What the component's heading says on this one entity, when the entity
    // makes it a different tool -- empty for the component's own name.
    [[nodiscard]] virtual std::string InspectorLabel(const EditorComponentInspectorContext&) const { return {}; }
    virtual PropertyEditResult SetInspectorValue(EditorComponentInspectorContext&, std::string_view /*key*/,
                                                 std::string_view /*value*/) const
    {
        return PropertyEditResult::Gone;
    }
    virtual PropertyEditResult ActInspector(EditorComponentInspectorContext&, std::string_view /*key*/,
                                            std::string_view /*verb*/, std::string_view /*choice*/) const
    {
        return PropertyEditResult::Gone;
    }
    // What the entity-reference property `key` may name, asked when its picker
    // opens; none for a key that is not one. Picking and clearing arrive as
    // SetInspectorValue, the target's identity as text or empty. Asked too with the name of each
    // plain field that refers to an entity, where none admits any and the field writes itself.
    [[nodiscard]] virtual std::optional<EntityReferenceFilter> ReferenceFilter(const EditorComponentInspectorContext&,
                                                                               std::string_view /*key*/) const
    {
        return std::nullopt;
    }
    // What the component starts as when added to this entity, written over its
    // defaults in `added` (the component's bytes): a collider sized to the
    // entity's mesh, a link with an id of its own. Left alone, the component
    // starts as its defaults.
    virtual void PrepareAdded(const EditorComponentInspectorContext&, std::span<std::byte> /*added*/) const {}
    // Catalog actions about what this component makes of its entity, offered
    // on the component's heading: a brush's bake and export.
    [[nodiscard]] virtual std::span<const std::string_view> Actions() const { return {}; }
    [[nodiscard]] virtual bool AllowEntityScale() const { return true; }
    virtual ~IEditorComponentAdapter() = default;
};

// The component bytes `added` changed by `edit` as the `Component` they hold;
// left alone when they are not one's.
template <typename Component, typename Edit>
void EditAddedAs(std::span<std::byte> added, Edit&& edit)
{
    static_assert(std::is_trivially_copyable_v<Component>);
    if (added.size() != sizeof(Component))
        return;
    Component component;
    std::memcpy(&component, added.data(), sizeof(Component));
    edit(component);
    std::memcpy(added.data(), &component, sizeof(Component));
}

struct IComponentSerializer;

class EditorComponentAdapterRegistry
{
public:
    bool Register(std::unique_ptr<IEditorComponentAdapter> adapter);
    [[nodiscard]] const IEditorComponentAdapter* Find(ComponentTypeId type) const;
    // Whether some adapter's rows present `type` (PresentedComponents).
    [[nodiscard]] bool IsPresented(ComponentTypeId type) const;

    // Registered adapters paired with the serializer that answers "does this
    // entity have the component". Iterating these (rather than every registered
    // component type) keeps affordance work proportional to what actually
    // authors affordances, which is a handful of types at most.
    struct Entry
    {
        const IEditorComponentAdapter* Adapter;
        const IComponentSerializer*    Serializer;
    };
    [[nodiscard]] std::span<const Entry> Entries() const { ResolveEntries(); return Resolved; }

    // The subset the per-entity affordance pass walks. Resolved as a prefix of
    // Entries, so an adapter that draws only inspector rows costs that loop
    // nothing at all rather than one component lookup per visible entity.
    [[nodiscard]] std::span<const Entry> ViewportEntries() const
    {
        ResolveEntries();
        return { Resolved.data(), ViewportCount };
    }

private:
    // Rebuilt lazily when the adapter set or the serializer registry changes;
    // both are bring-up-time facts, so this settles after the first build.
    void ResolveEntries() const;

    std::unordered_map<ComponentTypeId, std::unique_ptr<IEditorComponentAdapter>> Adapters;
    mutable std::vector<Entry> Resolved;
    mutable std::size_t ViewportCount = 0;
    mutable std::size_t ResolvedSerializerCount = 0;
};

class EditorAffordanceService
{
public:
    EditorAffordanceService(WorldDocument& world, SelectionService& selection,
                            CommandStack& commands, GridSettings& grid);

    [[nodiscard]] EditorComponentAdapterRegistry& Registry() { return Adapters; }
    void Build(ViewportAffordanceOutput& output) const;
    void PointAt(std::string_view field) { PointedField = field; }
    // What the pointer at `point` in `viewport` picks among the proxies and
    // markers, with its distance along `ray` (the ray through `point`).
    [[nodiscard]] std::optional<std::pair<SelectableRef, float>> Pick(
        const EditorViewport& viewport, Vec2d point, const Ray3d& ray, const EditorScene& scene) const;
    [[nodiscard]] bool AllowsScaleForSelection() const;
    [[nodiscard]] bool HasEditTargets() const;

    // How many times Build has run. Affordances are rebuilt from several places
    // per frame (each viewport, the overlay, hit-testing); this exists so a test
    // can bound that rather than guess at it.
    [[nodiscard]] std::uint64_t BuildCount() const { return Builds; }

private:
    void AppendZoneBoundsTarget(ViewportAffordanceOutput& output) const;

    mutable std::uint64_t Builds = 0;
    std::string PointedField;

    WorldDocument& World;
    SelectionService& Selection;
    CommandStack& Commands;
    GridSettings& Grid;
    EditorComponentAdapterRegistry Adapters;
    mutable EntityMarkers Markers;
};
