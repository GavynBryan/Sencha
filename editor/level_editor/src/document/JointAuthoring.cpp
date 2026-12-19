#include "document/JointAuthoring.h"

#include "authoring/EntityReferences.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/WorldDocument.h"

#include <math/geometry/3d/ApertureFrame.h>
#include <physics/AuthoredJoint.h>
#include <physics/components/Collider.h>
#include <physics/components/RigidBody.h>
#include <zone/WorldConnectionComponents.h>

#include <format>
#include <string>
#include <string_view>
#include <utility>

namespace
{
bool IsDynamic(const PlacedJointEnd& end)
{
    return !end.IsWorld() && IsDynamicBody(*end.Scene, end.Entity);
}

// As the binding describes it when nothing has moved yet.
JointFault FaultAsPlaced(PhysicsJoint joint, const Transform3f& pose, const PlacedJointEnd& a, const PlacedJointEnd& b)
{
    joint.Placed = KeepPose(pose.Position, pose.Rotation);
    joint.InA = PoseWithin(joint.Placed, a.Pose.Position, a.Pose.Rotation);
    joint.InB = PoseWithin(joint.Placed, b.Pose.Position, b.Pose.Rotation);
    const auto now = [](const PlacedJointEnd& end) {
        return JointEndNow{ end.IsWorld() ? JointEnd::World() : JointEnd{}, end.Pose.Scale };
    };
    return FaultOf(DescribeJoint(joint, now(a), now(b), pose.Scale));
}

std::string ProblemOf(const PhysicsJoint& joint, const Transform3f& pose, const PlacedJointEnd& a, const PlacedJointEnd& b)
{
    if (!a.IsWorld() && a.Scene == b.Scene && a.Entity == b.Entity)
        return "Both ends are the same thing.";
    for (const PlacedJointEnd* end : { &a, &b })
    {
        const std::string_view name = end == &a ? "End A" : "End B";
        if (!end->IsWorld() && end->Scene->TryGetBrush(end->Entity) != nullptr)
            return std::format("{} is a brush, which is part of the level. Use the world instead.", name);
        if (!end->IsWorld() && !CanHoldJoint(*end->Scene, end->Entity))
            return std::format("{} has no collider, so the joint holds nothing.", name);
    }
    if (!IsDynamic(a) && !IsDynamic(b))
        return "Neither end can move. One of them needs a collider whose motion is Dynamic.";
    const JointFault fault = FaultAsPlaced(joint, pose, a, b);
    return fault == JointFault::None ? std::string{} : std::string(DescribeJointFault(fault));
}

// Whether an opening of the document stands between the joint and an end in the same document. Positions
// of another document are in another frame.
bool ReachesThroughPortal(const EditorDocument& document, const Vec3d& from, const PlacedJointEnd& end)
{
    const World& world = document.GetRegistry().Components;
    if (end.IsWorld() || end.Scene != &document.GetScene() || !world.IsRegistered<LinkAperture>())
        return false;
    bool crosses = false;
    world.ForEachComponent<LinkAperture>([&](EntityId entity, const LinkAperture& aperture) {
        const Transform3f* pose = document.GetScene().TryGetWorldTransform(entity);
        crosses |= pose != nullptr && CheckApertureFrame(*pose, aperture.HalfExtents) == ApertureFrameFault::None
            && CrossAperture(MakeApertureFrame(*pose, aperture.HalfExtents), from, end.Pose.Position).has_value();
    });
    return crosses;
}

ContentRiskRecord JointWarning(const EditorScene& scene, EntityId joint, std::string_view rule, std::string message)
{
    return { .Severity = ContentRiskSeverity::Warning,
             .Kind = ContentRiskSourceKind::Entity,
             .SourceId = scene.PersistentIdOf(joint).Value,
             .RuleId = std::string(rule),
             .Message = std::move(message) };
}

// Says what is wrong with one joint of `document`. The ends are as far as they were found.
void ReportJoint(const EditorDocument& document, EntityId entity, const PhysicsJoint& joint,
                 const JointEndLookup& a, const JointEndLookup& b, std::vector<ContentRiskRecord>& records)
{
    const EditorScene& scene = document.GetScene();
    const Transform3f* pose = scene.TryGetWorldTransform(entity);
    bool judgeable = pose != nullptr;
    for (const auto& [end, name] : { std::pair(&a, "End A"), std::pair(&b, "End B") })
    {
        if (end->IsMissing)
            records.push_back(JointWarning(scene, entity, "physics.joint.end_missing",
                                           std::format("{} names something that is not in the level.", name)));
        judgeable &= end->End.has_value();
    }
    if (!judgeable)
        return;
    if (std::string problem = ProblemOf(joint, *pose, *a.End, *b.End); !problem.empty())
        records.push_back(JointWarning(scene, entity, "physics.joint.not_made", std::move(problem)));
    if (ReachesThroughPortal(document, pose->Position, *a.End)
        || ReachesThroughPortal(document, pose->Position, *b.End))
        records.push_back(
            JointWarning(scene, entity, "physics.joint.through_portal",
                         "A portal stands between the joint and an end. A joint does not pass through one."));
}
} // namespace

bool CanHoldJoint(const EditorScene& scene, EntityId entity)
{
    return scene.GetRegistry().Components.TryGetIfRegistered<Collider>(entity) != nullptr
        && scene.TryGetBrush(entity) == nullptr;
}

bool IsDynamicBody(const EditorScene& scene, EntityId entity)
{
    const RigidBody* body = scene.GetRegistry().Components.TryGetIfRegistered<RigidBody>(entity);
    return body != nullptr && body->Motion == BodyMotion::Dynamic;
}

JointEndLookup LookUpJointEnd(WorldDocument& world, const PersistableRef& end)
{
    if (IsWorldEnd(end))
        return { .End = PlacedJointEnd{} };
    if (!end.Target.IsValid())
        return {};
    const EntityReferenceReading reading = ReadEntityReference(world, PersistentEntityIdToString(end.Target));
    if (reading.State == EntityReferenceState::Missing)
        return { .End = std::nullopt, .IsMissing = true };
    if (reading.State != EntityReferenceState::Loaded)
        return {};
    const EditorScene& scene = reading.Document->GetScene();
    const Transform3f* pose = scene.TryGetWorldTransform(reading.Entity);
    if (pose == nullptr)
        return {};
    return { .End = PlacedJointEnd{ .Scene = &scene, .Entity = reading.Entity, .Pose = *pose } };
}

void ReportJointProblems(WorldDocument& world, std::vector<ContentRiskRecord>& records)
{
    for (const EditorDocument* document : world.OpenDocuments())
    {
        const World& components = document->GetRegistry().Components;
        if (!components.IsRegistered<PhysicsJoint>())
            continue;
        components.ForEachComponent<PhysicsJoint>([&](EntityId entity, const PhysicsJoint& joint) {
            ReportJoint(*document, entity, joint, LookUpJointEnd(world, joint.A), LookUpJointEnd(world, joint.B),
                        records);
        });
    }
}
