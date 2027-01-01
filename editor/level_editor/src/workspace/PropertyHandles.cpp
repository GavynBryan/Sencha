#include "workspace/PropertyHandles.h"

#include "authoring/ComponentPropertySource.h"
#include "authoring/EditorComponentAdapter.h"
#include "authoring/JointEditorAdapter.h"
#include "authoring/RuntimeFieldText.h"
#include "document/DocumentSerialization.h"
#include "editmodes/ManipulatorSession.h"
#include "properties/PropertyEditSession.h"
#include "workspace/EditorWorkspace.h"

#include <physics/RigidBodyBinding.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <optional>
#include <span>
#include <utility>

namespace
{
using Reading = PropertyHandleRule::Reading;

// Design pixels a slide's knob stands beside its axis, clear of the move handles.
constexpr float kBesideAxisDp = 28.0f;

HandleShape RingAbout(const Transform3f& object, const Reading& reading)
{
    return RadiusRing{ .Centre = object.Position, .Value = reading.Value };
}

HandleShape WheelOver(const Transform3f& object, const Reading& reading)
{
    return WheeledNumber{ .Centre = object.Position, .Value = reading.Value };
}

HandleShape ConeForward(const Transform3f& object, const Reading& reading)
{
    return AngleFan{ .Apex = object.Position, .Axis = object.Forward(), .Across = std::nullopt,
                     .EdgeLength = reading.Reach, .Side = reading.Side, .Value = reading.Value };
}

HandleShape SpreadUpward(const Transform3f& object, const Reading& reading)
{
    return AngleFan{ .Apex = object.Position, .Axis = object.Forward(), .Across = object.Up(),
                     .Measure = FanMeasure::EdgeToEdge, .Side = reading.Side, .Value = reading.Value,
                     .Largest = 179.0f };
}

HandleShape LeanFromUp(const Transform3f& object, const Vec3d& toward, const Reading& reading)
{
    return AngleFan{ .Apex = object.Position, .Axis = object.Up(), .Across = toward,
                     .EdgeLength = kJointLimitRadius, .Side = reading.Side, .Value = reading.Value,
                     .Smallest = 0.0f, .Largest = 180.0f, .Outlined = false };
}

HandleShape LeanToTheRight(const Transform3f& object, const Reading& reading)
{
    return LeanFromUp(object, object.Right(), reading);
}

HandleShape LeanForward(const Transform3f& object, const Reading& reading)
{
    return LeanFromUp(object, object.Forward(), reading);
}

HandleShape TurnAboutUp(const Transform3f& object, const Reading& reading)
{
    return TurnLimit{ .Centre = object.Position, .Axis = object.Up(), .Zero = object.Right(), .Side = reading.Side,
                      .Value = reading.Value };
}

HandleShape SlideAlongUp(const Transform3f& object, const Reading& reading)
{
    constexpr float kEndless = std::numeric_limits<float>::max();
    return AxisDistance{ .Origin = object.Position, .Axis = object.Up(), .Value = reading.Value,
                         .Smallest = reading.Side < 0.0f ? -kEndless : 0.0f,
                         .Largest = reading.Side < 0.0f ? 0.0f : kEndless,
                         .KnobOffsetDp = object.Right() * (kBesideAxisDp * reading.Side) };
}

constexpr PropertyHandleRule kRules[] = {
    { "PointLight", "range", RingAbout },
    { "PointLight", "intensity", WheelOver },
    { "SpotLight", "range", RingAbout },
    { "SpotLight", "outer_angle_degrees", ConeForward, 1.0f, "range" },
    { "SpotLight", "inner_angle_degrees", ConeForward, -1.0f, "range" },
    { "SpotLight", "intensity", WheelOver },
    { "Camera", "fov_y_radians", SpreadUpward },
    { "PhysicsJoint", "min_angle", TurnAboutUp, -1.0f },
    { "PhysicsJoint", "max_angle", TurnAboutUp, 1.0f },
    { "PhysicsJoint", "min_position", SlideAlongUp, -1.0f },
    { "PhysicsJoint", "max_position", SlideAlongUp, 1.0f },
    { "PhysicsJoint", "max_swing", LeanToTheRight },
    { "PhysicsJoint", "max_swing_across", LeanForward },
};

const RuntimeField* FieldNamed(const IComponentSerializer& serializer, std::string_view name)
{
    const std::span<const RuntimeField> fields = serializer.RuntimeFields();
    const auto found = std::ranges::find(fields, name, &RuntimeField::Name);
    return found != fields.end() ? &*found : nullptr;
}

// A property edited as its sheet's row is, its value as the row's text; an undo
// while a preview shows puts it back and ends the edit.
class PropertyTransaction final : public IValueEditTransaction<float>
{
public:
    explicit PropertyTransaction(const CommandStack& commands) : Commands(commands) {}

    [[nodiscard]] static std::unique_ptr<PropertyTransaction> Begin(ComponentPropertySource& source,
                                                                    const CommandStack& commands,
                                                                    const std::string& key)
    {
        auto edit = std::make_unique<PropertyTransaction>(commands);
        return edit->Session.Begin(source, key) ? std::move(edit) : nullptr;
    }

    void Preview(const float& value) override
    {
        EndIfUndone();
        if (Session.Preview(Text(value)) == PropertyEditResult::Applied)
            Previewed = true;
    }
    void Commit(const float& value) override
    {
        EndIfUndone();
        (void)Session.Commit(Text(value));
    }
    void Cancel() override { Session.Cancel(); }

private:
    static std::string Text(float value) { return std::format("{:.2f}", value); }

    // A preview holds the stack's pending edit until something undoes it.
    void EndIfUndone()
    {
        if (Previewed && !Commands.HasPendingEdit())
            Session.Cancel();
    }

    const CommandStack& Commands;
    PropertyEditSession Session;
    bool Previewed = false;
};
} // namespace

PropertyHandles::PropertyHandles(EditorWorkspace& workspace, ComponentPropertySource& components)
    : Workspace(workspace)
    , Components(components)
    , Edits([this] { return Views(); }, [this] { return Offered(); })
    , Pending(workspace.RegisterPendingEdit({ [this] { return Edits.IsChanging(); }, [this] { Edits.Finish(); },
                                              [this] { Edits.Cancel(); } }))
{
    for (const PropertyHandleRule& rule : kRules)
    {
        const IComponentSerializer* serializer = EditorSceneSerializers().FindByJsonKey(rule.Component);
        const RuntimeField* field = serializer != nullptr ? FieldNamed(*serializer, rule.Field) : nullptr;
        if (field == nullptr || field->ReadOnly || !IsRuntimeFieldEditable(*field))
            continue;
        Rules.push_back({ .Rule = &rule,
                          .Serializer = serializer,
                          .Field = field,
                          .Reach = rule.Reach.empty() ? nullptr : FieldNamed(*serializer, rule.Reach),
                          .Key = components.KeyOf(serializer->TypeId(), rule.Field),
                          .Label = RuntimeFieldLabel(*field) });
    }
}

void PropertyHandles::Publish()
{
    Workspace.Interaction.Overlay.Handles = Edits.Publish();
    // What the pointed knob changes is shown by the component that draws it.
    const std::string& key = Edits.PointedKey();
    const auto rule = std::ranges::find_if(Rules, [&](const ResolvedRule& one) { return key.ends_with("/" + one.Key); });
    Workspace.Affordances->PointAt(rule != Rules.end() ? rule->Field->Name : std::string_view{});
}

std::vector<HandleView> PropertyHandles::Views() const
{
    std::vector<HandleView> views;
    for (const std::unique_ptr<EditorViewport>& viewport : Workspace.Layout.All())
        if (const Rect2d region = viewport->Region(); region.Width() > 0.0f && region.Height() > 0.0f)
            views.push_back({ .Id = viewport->Id, .Projection = viewport->Projection() });
    return views;
}

std::vector<ValueHandle> PropertyHandles::Offered() const
{
    std::vector<ValueHandle> handles;
    const EntityId entity = Components.Entity();
    if (Workspace.Selection.GetSelection().size() != 1 || !entity.IsValid())
        return handles;
    const EditorScene& scene = Workspace.World.FocusDocument().GetScene();
    const Transform3f* object = scene.TryGetWorldTransform(entity);
    if (object == nullptr || !scene.IsEntityEffectivelyVisible(entity)
        || scene.IsEntityEffectivelyLocked(entity))
        return handles;
    AppendFieldHandles(entity, *object, handles);
    AppendAdapterHandles(entity, *object, handles);
    // Another object's handle of the same field is another handle.
    for (ValueHandle& handle : handles)
        handle.Key = std::format("{}/{}", PackEntity(entity), handle.Key);
    return handles;
}

void PropertyHandles::AppendFieldHandles(EntityId entity, const Transform3f& object,
                                         std::vector<ValueHandle>& handles) const
{
    const World& world = Workspace.World.FocusDocument().GetScene().GetRegistry().Components;
    for (const ResolvedRule& rule : Rules)
    {
        const ComponentId id = world.GetComponentIdByType(rule.Serializer->TypeId());
        const void* bytes = id != InvalidComponentId ? world.GetComponentRaw(entity, id) : nullptr;
        const std::optional<double> value = RuntimeFieldNumber(*rule.Field, bytes);
        if (!value || !Components.ShowsField(entity, rule.Serializer->TypeId(), rule.Field->Name))
            continue;
        const double reach = rule.Reach != nullptr ? RuntimeFieldNumber(*rule.Reach, bytes).value_or(0.0) : 0.0;
        handles.push_back({ .Key = rule.Key,
                            .Label = rule.Label,
                            .Shape = rule.Rule->Place(object, { .Value = static_cast<float>(*value),
                                                               .Reach = static_cast<float>(reach),
                                                               .Side = rule.Rule->Side }),
                            .BeginEdit = [&source = Components, &commands = Workspace.Commands, key = rule.Key] {
                                return PropertyTransaction::Begin(source, commands, key);
                            } });
    }
}

void PropertyHandles::AppendAdapterHandles(EntityId entity, const Transform3f& object,
                                           std::vector<ValueHandle>& handles) const
{
    EditorDocument& document = Workspace.World.FocusDocument();
    EditorScene& scene = document.GetScene();
    const EditorComponentContext context{ .World = Workspace.World, .Document = document, .Scene = scene,
                                          .Commands = Workspace.Commands, .Entity = entity, .Transform = object,
                                          .Selected = true,
                                          .PointsInReach = Workspace.Interaction.Manipulators != nullptr
                                              && Workspace.Interaction.Manipulators->OffersComponentHandles() };
    for (const EditorComponentAdapterRegistry::Entry& entry : Workspace.Affordances->Registry().Entries())
        if (entry.Serializer->HasComponent(entity, scene.GetRegistry()))
            for (ValueHandle& handle : entry.Adapter->Handles(context))
                handles.push_back(std::move(handle));
}
