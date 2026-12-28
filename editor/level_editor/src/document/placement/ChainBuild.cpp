#include "ChainBuild.h"

#include "ChainPlan.h"

#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/EntityChangeSet.h"

#include <world/transform/DerivedTransform.h>

#include <algorithm>
#include <string_view>
#include <utility>

namespace
{
PersistableRef Naming(PersistentEntityId body)
{
    return { .Entity = {}, .Target = body };
}

class ChainBuilder
{
public:
    ChainBuilder(const ChainPlan& plan, EditorDocument& document, EntityChangeRecorder& recorder)
        : Plan(plan)
        , Document(document)
        , Recorder(recorder)
    {
    }

    std::vector<EntityId> Build(const std::string& prefab)
    {
        EditorScene& scene = Document.GetScene();
        Group = scene.CreateEntity(Transform3f::Translation(Plan.From.Point), "Chain");
        if (!PlaceLinks(prefab))
        {
            scene.DestroyEntity(Group);
            return {};
        }
        Recorder.Created(Group);
        JoinLinks();
        if (Plan.HasTie())
            Tie();
        return { Group };
    }

private:
    // One body for each link, or nothing placed and nothing recorded.
    bool PlaceLinks(const std::string& prefab)
    {
        std::vector<Transform3f> within = Plan.Links;
        for (Transform3f& link : within)
            link.Position = link.Position - Plan.From.Point;
        const PersistentEntityId group = Document.GetScene().PersistentIdOf(Group);
        const std::vector<SceneInstanceId> placed = Document.PlaceSceneInstances(prefab, within, group);
        for (const SceneInstanceId instance : placed)
        {
            const SceneInstanceRecord& record = *Document.FindSceneInstance(instance);
            const auto body = std::ranges::find(record.EntityIds, Plan.Link.Body,
                                                &std::pair<SceneElementPath, PersistentEntityId>::first);
            if (body != record.EntityIds.end())
                Bodies.push_back(body->second);
        }
        if (placed.size() != Plan.Links.size() || Bodies.size() != Plan.Links.size())
        {
            Document.RemoveSceneInstances(placed);
            return false;
        }
        for (const SceneInstanceId instance : placed)
            Recorder.Placed(instance);
        return true;
    }

    void JoinLinks()
    {
        for (std::size_t index = 0; index < Plan.Joints.size(); ++index)
        {
            Transform3f pose = Transform3f::Translation(Plan.Joints[index]);
            pose.Rotation = Plan.JointTurn;
            AddJoint("Chain Joint", pose,
                     { .Kind = Plan.Settings.Kind,
                       .A = Naming(index == 0 ? Plan.From.Body : Bodies[index - 1]),
                       .B = Naming(index < Bodies.size() ? Bodies[index] : Plan.To.Body),
                       .MaxSwing = Plan.Settings.Lean,
                       .MaxSwingAcross = Plan.Settings.Lean,
                       .Friction = Plan.Settings.Grip });
        }
    }

    // No longer than it was placed, so what hangs on the chain hangs from the anchor and not from
    // every link. The ends still meet each other, or a weight would pass through what holds it.
    void Tie()
    {
        const PersistentEntityId end = Plan.To.IsHeld ? Plan.To.Body : Bodies.back();
        AddJoint("Chain Tie", Transform3f::Translation(Plan.From.Point),
                 { .Kind = JointKind::Distance,
                   .A = Naming(Plan.From.Body),
                   .B = Naming(end),
                   .EndsCollide = true,
                   .OffsetA = PointOn(Plan.From.Body, Plan.From.Point),
                   .OffsetB = PointOn(end, Plan.To.Point) });
    }

    // In the space of `body`, or of the tie, which stands unturned at the anchor, for the world.
    [[nodiscard]] Vec3d PointOn(PersistentEntityId body, const Vec3d& point) const
    {
        const EditorScene& scene = Document.GetScene();
        if (!body.IsValid())
            return point - Plan.From.Point;
        return ComposeWorldTransform(scene.GetRegistry().Components, scene.EntityWithPersistentId(body))
            .InverseTransformPoint(point);
    }

    void AddJoint(std::string_view name, const Transform3f& pose, const PhysicsJoint& joint)
    {
        EditorScene& scene = Document.GetScene();
        const EntityId entity = scene.CreateEntity(Transform3f::Identity(), name);
        (void)scene.SetParent(entity, Group);
        scene.SetWorldTransform(entity, pose);
        scene.GetRegistry().Components.AddComponent(entity, joint);
        Recorder.Created(entity);
    }

    const ChainPlan& Plan;
    EditorDocument& Document;
    EntityChangeRecorder& Recorder;
    EntityId Group{};
    std::vector<PersistentEntityId> Bodies; // in the links' order
};
} // namespace

std::vector<EntityId> BuildChain(const std::string& prefab, const ChainPlan& plan, EditorDocument& document,
                                 EntityChangeRecorder& recorder)
{
    return ChainBuilder(plan, document, recorder).Build(prefab);
}
