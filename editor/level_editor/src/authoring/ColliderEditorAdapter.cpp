#include "authoring/ColliderEditorAdapter.h"

#include "EditorTheme.h"
#include "authoring/ColliderHandles.h"
#include "authoring/EntityValueTransaction.h"
#include "commands/CommandStack.h"
#include "document/EditorDocument.h"
#include "document/DocumentSerialization.h"
#include "document/EditorScene.h"
#include "document/commands/RawComponentAddCommand.h"
#include "document/commands/RawComponentRemoveCommand.h"
#include "document/commands/ValueCommand.h"
#include "handles/CollisionShapeHandles.h"
#include "properties/CollisionShapeProperties.h"
#include "properties/SettingProperties.h"
#include "render/LineShapes.h"

#include <ecs/World.h>
#include <physics/CollisionProfiles.h>
#include <physics/CollisionShape.h>
#include <physics/RigidBodyBinding.h>
#include <physics/components/Collider.h>
#include <physics/components/RigidBody.h>
#include <render/StaticMeshComponent.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/serialization/NamedIdVocabulary.h>
#include <render/static_mesh/GpuStaticMesh.h>
#include <render/static_mesh/StaticMeshCache.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <format>
#include <string>
#include <utility>
#include <vector>

namespace
{
constexpr std::array<std::string_view, 3> kMotions = { "Static", "Kinematic", "Dynamic" };
constexpr std::array<BodyMotion, 3> kMotionKinds = { BodyMotion::Static, BodyMotion::Kinematic, BodyMotion::Dynamic };
constexpr float kSmallest = 0.001f;

const Collider* ColliderOf(const EditorScene& scene, EntityId entity)
{
    const World& world = scene.GetRegistry().Components;
    return world.IsRegistered<Collider>() ? world.TryGet<Collider>(entity) : nullptr;
}

std::vector<std::string_view> ProfileChoices(const World& world)
{
    std::vector<std::string_view> choices{ "None" };
    NamedIdField<CollisionProfileId>::Vocabulary().Names(world, choices);
    return choices;
}

const RigidBody* BodyOf(const EditorScene& scene, EntityId entity)
{
    const World& world = scene.GetRegistry().Components;
    return world.IsRegistered<RigidBody>() ? world.TryGet<RigidBody>(entity) : nullptr;
}

BodyMotion MotionOf(const EditorScene& scene, EntityId entity)
{
    const RigidBody* body = BodyOf(scene, entity);
    return body != nullptr ? body->Motion : BodyMotion::Static;
}

std::string VectorText(const Vec3d& value)
{
    return std::format("{}, {}, {}", NumberText(value.X), NumberText(value.Y), NumberText(value.Z));
}

// `bounds` is in the box's own frame, so a drag of one face keeps the opposite one where it was.
CollisionShape ShapeFromBox(CollisionShape before, const Aabb3d& bounds)
{
    const Vec3d half = bounds.HalfExtent();
    before.HalfExtents = Vec3d(std::max(half.X, kSmallest), std::max(half.Y, kSmallest), std::max(half.Z, kSmallest));
    before.Center += before.Orientation.RotateVector(bounds.Center());
    return before;
}

class ColliderEditorAdapter final : public IEditorComponentAdapter
{
public:
    explicit ColliderEditorAdapter(ColliderMeshBounds meshBounds) : MeshBounds(std::move(meshBounds)) {}

    [[nodiscard]] ComponentTypeId Type() const override { return ResolveComponentTypeId<Collider>(); }

    bool AuthorsViewportAffordances() const override { return true; }

    void BuildViewport(const EditorComponentContext& context, ViewportAffordanceOutput& output) const override
    {
        const Collider* collider = ColliderOf(context.Scene, context.Entity);
        // A cooked mesh shape is the brush cook's, never authored here.
        if (collider == nullptr || collider->Mesh.IsValid())
            return;
        Vec4 colour = collider->IsTrigger ? EditorTheme::VolumeEdge : EditorTheme::ColliderEdge;
        if (!context.Selected)
            colour.W = 0.45f;
        AppendCollisionShapeEdges(output.Lines, PlaceCollisionShape(collider->Shape, context.Transform), colour,
                                  EditorTheme::OverlayLinePixels);
        if (!context.Selected || collider->Shape.Type != CollisionShapeType::Box)
            return;

        const CollisionShape& shape = collider->Shape;
        const Transform3f frame(context.Transform.TransformPoint(shape.Center),
                                context.Transform.Rotation * shape.Orientation, context.Transform.Scale);
        output.Aabbs.push_back(AabbEditTarget{
            .LocalToWorld = frame,
            .Value = Aabb3d::FromCenterHalfExtent(Vec3d::Zero(), shape.HalfExtents),
            .BeginEdit = [context, shape] {
                return std::make_unique<EntityValueTransaction<Aabb3d, CollisionShape>>(context, shape, ShapeFromBox,
                                                                                       WriteColliderShape);
            },
        });
    }

    std::vector<ValueHandle> Handles(const EditorComponentContext& context) const override
    {
        const Collider* collider = ColliderOf(context.Scene, context.Entity);
        return collider != nullptr && !collider->Mesh.IsValid() ? ColliderHandles(context, *collider)
                                                                : std::vector<ValueHandle>{};
    }

    bool AuthorsInspectorRows() const override { return true; }

    std::vector<PropertyNode> InspectorNodes(const EditorComponentInspectorContext& context) const override
    {
        const Collider* collider = ColliderOf(context.Scene, context.Entity);
        if (collider == nullptr)
            return {};
        const CollisionShape& shape = collider->Shape;
        std::vector<PropertyNode> nodes;

        for (PropertyNode& node : CollisionShapeProperties(shape))
            nodes.push_back(std::move(node));
        nodes.front().Descriptor.Tooltip = "What the body collides as. Sizes are in the entity's own frame: the "
                                           "collider scales with the entity, as its mesh does.";
        if (MeshBounds(context.Document, context.Entity).has_value())
            nodes.front().Descriptor.Verbs.push_back({ .Id = "fit", .Label = "Fit to Mesh" });
        if (shape.Orientation != Quatf::Identity())
        {
            PropertyNode turned = NoteProperty("turned", "Turned", "Against the entity, as a cook fitted it.");
            turned.Descriptor.Verbs.push_back({ .Id = "straighten", .Label = "Straighten" });
            nodes.push_back(std::move(turned));
        }
        nodes.push_back(ToggleProperty("sensor", "Sensor", collider->IsTrigger,
                                       "Reports what overlaps it instead of blocking."));
        nodes.push_back(NumberProperty("friction", "Friction", collider->Friction, 0.0, -1.0, 0.05,
                                       "How much it grips what slides on it. A contact uses the square root of "
                                       "both surfaces' product."));
        nodes.push_back(NumberProperty("restitution", "Bounce", collider->Restitution, 0.0, 1.0, 0.05,
                                       "How much of an impact's speed comes back, from 0 to 1. A contact uses the "
                                       "higher of both surfaces'."));
        nodes.push_back(ChoiceProperty("profile", "Profile",
                                       ProfileChoices(context.Scene.GetRegistry().Components),
                                       collider->Profile.Value,
                                       "What it is and what it meets. None is World for what never moves and Prop "
                                       "for what does."));
        nodes.push_back(ChoiceProperty(
            "motion", "Motion", kMotions,
            static_cast<std::size_t>(std::ranges::find(kMotionKinds, MotionOf(context.Scene, context.Entity))
                                     - kMotionKinds.begin()),
            "Static never moves. Kinematic is moved by its transform. Dynamic falls and is pushed, and a save "
            "keeps where it went."));

        if (const Transform3f* transform = context.Scene.TryGetWorldTransform(context.Entity);
            transform != nullptr && transform->Scale != Vec3d::One())
            nodes.push_back(NoteProperty("scaled", "In the level", ScaledText(*transform, shape)));
        return nodes;
    }

    PropertyEditResult SetInspectorValue(EditorComponentInspectorContext& context, std::string_view key,
                                         std::string_view value) const override
    {
        const Collider* current = ColliderOf(context.Scene, context.Entity);
        if (current == nullptr)
            return PropertyEditResult::Gone;
        if (key == "motion")
            return SetMotion(context, value);
        Collider after = *current;
        if (key == "sensor")
        {
            const std::optional<bool> on = ParseToggle(value);
            if (!on)
                return PropertyEditResult::Refused;
            after.IsTrigger = *on;
        }
        else if (key == "friction")
        {
            const std::optional<double> friction = ParseNumber(value);
            if (!friction || *friction < 0.0)
                return PropertyEditResult::Refused;
            after.Friction = static_cast<float>(*friction);
        }
        else if (key == "restitution")
        {
            const std::optional<double> restitution = ParseNumber(value, 0.0, 1.0);
            if (!restitution)
                return PropertyEditResult::Refused;
            after.Restitution = static_cast<float>(*restitution);
        }
        else if (key == "profile")
        {
            const std::vector<std::string_view> profiles = ProfileChoices(context.Scene.GetRegistry().Components);
            const std::optional<std::size_t> index = ParseChoice(value, profiles);
            if (!index)
                return PropertyEditResult::Refused;
            after.Profile = CollisionProfileId{ static_cast<std::uint32_t>(*index) };
        }
        else if (const PropertyEditResult edited = SetCollisionShapeProperty(after.Shape, key, value);
                 edited != PropertyEditResult::Applied)
            return edited;
        return Commit(context, *current, after);
    }

    PropertyEditResult ActInspector(EditorComponentInspectorContext& context, std::string_view key,
                                    std::string_view verb, std::string_view /*choice*/) const override
    {
        const Collider* current = ColliderOf(context.Scene, context.Entity);
        if (current == nullptr)
            return PropertyEditResult::Gone;
        Collider after = *current;
        if (key == "shape" && verb == "fit")
        {
            const std::optional<Aabb3d> bounds = MeshBounds(context.Document, context.Entity);
            if (!bounds)
                return PropertyEditResult::Refused;
            after.Shape = CollisionShapeIn(current->Shape.Type, *bounds);
        }
        else if (key == "turned" && verb == "straighten")
            after.Shape.Orientation = Quatf::Identity();
        else
            return PropertyEditResult::Gone;
        return Commit(context, *current, after);
    }

    // Added to an entity with a mesh, a collider starts as a box around it.
    void PrepareAdded(const EditorComponentInspectorContext& context, std::span<std::byte> added) const override
    {
        const std::optional<Aabb3d> bounds = MeshBounds(context.Document, context.Entity);
        if (!bounds)
            return;
        EditAddedAs<Collider>(added, [&](Collider& collider) {
            collider.Shape = CollisionShapeIn(CollisionShapeType::Box, *bounds);
        });
    }

private:
    static PropertyEditResult SetMotion(EditorComponentInspectorContext& context, std::string_view value)
    {
        const std::optional<std::size_t> index = ParseChoice(value, kMotions);
        if (!index)
            return PropertyEditResult::Refused;
        const BodyMotion motion = kMotionKinds[*index];
        const RigidBody* body = BodyOf(context.Scene, context.Entity);
        if (MotionOf(context.Scene, context.Entity) == motion)
            return PropertyEditResult::Unchanged;
        World& world = context.Scene.GetRegistry().Components;
        IComponentSerializer* serializer = EditorSceneSerializers().FindByType(ResolveComponentTypeId<RigidBody>());
        if (serializer == nullptr || !world.IsRegistered<RigidBody>())
            return PropertyEditResult::Refused;
        if (motion == BodyMotion::Static)
            context.Commands.Execute(std::make_unique<RawComponentRemoveCommand>(context.Entity, *serializer,
                                                                                 context.Scene, context.Document));
        else if (body == nullptr)
        {
            const RigidBody added{ .Motion = motion };
            std::vector<std::byte> bytes(sizeof(RigidBody));
            std::memcpy(bytes.data(), &added, sizeof(RigidBody));
            context.Commands.Execute(std::make_unique<RawComponentAddCommand>(
                context.Entity, world.GetComponentId<RigidBody>(), std::move(bytes), context.Scene, context.Document));
        }
        else
        {
            RigidBody after = *body;
            after.Motion = motion;
            context.Commands.Execute(std::make_unique<ValueCommand<RigidBody>>(
                *body, after,
                [&scene = context.Scene, entity = context.Entity](const RigidBody& set) {
                    scene.SetComponent(entity, set);
                },
                context.Document));
        }
        return PropertyEditResult::Applied;
    }

    static std::string ScaledText(const Transform3f& transform, const CollisionShape& authored)
    {
        const CollisionShape shape = ScaledCollisionShape(authored, transform.Scale);
        switch (shape.Type)
        {
        case CollisionShapeType::Box:
            return std::format("{} m across", VectorText(shape.HalfExtents * 2.0f));
        case CollisionShapeType::Sphere:
            return std::format("radius {} m", NumberText(shape.Radius));
        case CollisionShapeType::Capsule:
            return std::format("radius {} m, {} m tall", NumberText(shape.Radius),
                               NumberText(2.0 * (shape.HalfHeight + shape.Radius)));
        }
        return {};
    }

    static PropertyEditResult Commit(EditorComponentInspectorContext& context, const Collider& before,
                                     const Collider& after)
    {
        if (after.Shape == before.Shape && after.IsTrigger == before.IsTrigger && after.Friction == before.Friction
            && after.Restitution == before.Restitution && after.Profile == before.Profile)
            return PropertyEditResult::Unchanged;
        context.Commands.Execute(std::make_unique<ValueCommand<Collider>>(
            before, after,
            [&scene = context.Scene, entity = context.Entity](const Collider& collider) {
                scene.SetComponent(entity, collider);
            },
            context.Document));
        return PropertyEditResult::Applied;
    }

    ColliderMeshBounds MeshBounds;
};
} // namespace

std::optional<Aabb3d> StaticMeshLocalBounds(const EditorDocument& document, EntityId entity)
{
    const StaticMeshCache* meshes = document.GetStaticMeshes();
    const World& world = document.GetScene().GetRegistry().Components;
    if (meshes == nullptr || !world.IsRegistered<StaticMeshComponent>())
        return std::nullopt;
    const StaticMeshComponent* component = world.TryGet<StaticMeshComponent>(entity);
    if (component == nullptr)
        return std::nullopt;
    const GpuStaticMesh* mesh = meshes->Get(component->Mesh);
    if (mesh == nullptr || !mesh->LocalBounds.IsValid())
        return std::nullopt;
    return mesh->LocalBounds;
}

std::unique_ptr<IEditorComponentAdapter> MakeColliderEditorAdapter(ColliderMeshBounds meshBounds)
{
    return std::make_unique<ColliderEditorAdapter>(std::move(meshBounds));
}
