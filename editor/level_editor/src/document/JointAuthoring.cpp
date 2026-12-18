#include "document/JointAuthoring.h"

#include "document/EditorDocument.h"
#include "document/EditorScene.h"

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
template <typename Component>
const Component* Holding(const PlacedJointEnd& end)
{
    return end.IsWorld() ? nullptr : end.Scene->GetRegistry().Components.TryGetIfRegistered<Component>(end.Entity);
}

bool IsDynamic(const PlacedJointEnd& end)
{
    const RigidBody* body = Holding<RigidBody>(end);
    return body != nullptr && body->Motion == BodyMotion::Dynamic;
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
        if (!end->IsWorld() && Holding<Collider>(*end) == nullptr)
            return std::format("{} has no collider, so the joint holds nothing.", name);
    }
    if (!IsDynamic(a) && !IsDynamic(b))
        return "Neither end can move. One of them needs a collider whose motion is Dynamic.";
    const JointFault fault = FaultAsPlaced(joint, pose, a, b);
    return fault == JointFault::None ? std::string{} : std::string(DescribeJointFault(fault));
}

// Whether an opening stands between the joint and what it holds.
bool ReachesThroughPortal(std::span<const EditorDocument* const> documents, const Vec3d& from, const PlacedJointEnd& end)
{
    if (end.IsWorld())
        return false;
    for (const EditorDocument* document : documents)
    {
        const World& world = document->GetRegistry().Components;
        if (!world.IsRegistered<LinkAperture>())
            continue;
        bool crosses = false;
        world.ForEachComponent<LinkAperture>([&](EntityId entity, const LinkAperture& aperture) {
            const Transform3f* pose = document->GetScene().TryGetWorldTransform(entity);
            crosses |= pose != nullptr && CheckApertureFrame(*pose, aperture.HalfExtents) == ApertureFrameFault::None
                && CrossAperture(MakeApertureFrame(*pose, aperture.HalfExtents), from, end.Pose.Position).has_value();
        });
        if (crosses)
            return true;
    }
    return false;
}
} // namespace

std::optional<PlacedJointEnd> FindJointEnd(std::span<const EditorDocument* const> documents, const PersistableRef& end)
{
    if (IsWorldEnd(end))
        return PlacedJointEnd{};
    for (const EditorDocument* document : documents)
    {
        const EditorScene& scene = document->GetScene();
        const EntityId entity = scene.EntityWithPersistentId(end.Target);
        const Transform3f* pose = entity.IsValid() ? scene.TryGetWorldTransform(entity) : nullptr;
        if (pose != nullptr)
            return PlacedJointEnd{ .Scene = &scene, .Entity = entity, .Pose = *pose };
    }
    return std::nullopt;
}

void ReportJointProblems(std::span<const EditorDocument* const> documents, std::vector<ContentRiskRecord>& records)
{
    for (const EditorDocument* document : documents)
    {
        const EditorScene& scene = document->GetScene();
        const World& world = document->GetRegistry().Components;
        if (!world.IsRegistered<PhysicsJoint>())
            continue;
        world.ForEachComponent<PhysicsJoint>([&](EntityId entity, const PhysicsJoint& joint) {
            const Transform3f* pose = scene.TryGetWorldTransform(entity);
            const std::optional<PlacedJointEnd> a = FindJointEnd(documents, joint.A);
            const std::optional<PlacedJointEnd> b = FindJointEnd(documents, joint.B);
            if (pose == nullptr || !a || !b)
                return;
            const auto report = [&](std::string_view rule, std::string message) {
                records.push_back({ .Severity = ContentRiskSeverity::Warning,
                                    .Kind = ContentRiskSourceKind::Entity,
                                    .SourceId = scene.PersistentIdOf(entity).Value,
                                    .RuleId = std::string(rule),
                                    .Message = std::move(message) });
            };
            if (std::string problem = ProblemOf(joint, *pose, *a, *b); !problem.empty())
                report("physics.joint.not_made", std::move(problem));
            if (ReachesThroughPortal(documents, pose->Position, *a) || ReachesThroughPortal(documents, pose->Position, *b))
                report("physics.joint.through_portal",
                       "A portal stands between the joint and an end. A joint does not pass through one.");
        });
    }
}
