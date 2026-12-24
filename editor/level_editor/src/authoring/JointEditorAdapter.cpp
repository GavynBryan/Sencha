#include "authoring/JointEditorAdapter.h"

#include "EditorTheme.h"
#include "authoring/AffordanceStrokes.h"
#include "authoring/ComponentValueCommit.h"
#include "authoring/WorldConnectionRows.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/JointAuthoring.h"
#include "document/WorldDocument.h"
#include "properties/SettingProperties.h"
#include "render/LineShapes.h"

#include <math/Angle.h>
#include <physics/components/PhysicsJoint.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
constexpr std::string_view kEndA = "a";
constexpr std::string_view kEndB = "b";
constexpr std::string_view kMotorTarget = "motor_target";
// Metres.
constexpr float kAxisHalfLength = 0.5f;
constexpr float kAnchorMark = 0.08f;
constexpr float kTrackTick = 0.1f;

constexpr std::uint32_t Bit(JointKind kind)
{
    return 1u << static_cast<std::uint32_t>(kind);
}

// Which kinds a field says something about. One that is not here means something to all of them.
struct FieldUse
{
    std::string_view Field;
    std::uint32_t Kinds;
};

constexpr std::uint32_t kDriven = Bit(JointKind::Hinge) | Bit(JointKind::Slider);
constexpr std::uint32_t kTiedAtPoints = Bit(JointKind::Distance) | Bit(JointKind::Pulley);
constexpr FieldUse kUses[] = {
    { "min_angle", Bit(JointKind::Hinge) },
    { "max_angle", Bit(JointKind::Hinge) },
    { "min_position", Bit(JointKind::Slider) },
    { "max_position", Bit(JointKind::Slider) },
    { "max_swing", Bit(JointKind::SwingTwist) },
    { "min_twist", Bit(JointKind::SwingTwist) },
    { "max_twist", Bit(JointKind::SwingTwist) },
    { "offset_a", kTiedAtPoints },
    { "offset_b", kTiedAtPoints },
    { "min_distance", Bit(JointKind::Distance) },
    { "max_distance", Bit(JointKind::Distance) },
    { "second_wheel", Bit(JointKind::Pulley) },
    { "ratio", Bit(JointKind::Pulley) },
    { "rope_length", Bit(JointKind::Pulley) },
    { "motor", kDriven },
    { "motor_max_force", kDriven },
    { "motor_acceleration", kDriven },
    { "break_torque", ~(kTiedAtPoints | Bit(JointKind::Ball)) },
    // Rows of the adapter's own stand for these.
    { kEndA, 0 },
    { kEndB, 0 },
    { kMotorTarget, 0 },
};

const PhysicsJoint* JointOn(const EditorScene& scene, EntityId entity)
{
    return scene.GetRegistry().Components.TryGetIfRegistered<PhysicsJoint>(entity);
}

EntityReferenceFilter BodiesOtherThan(EntityId joint, const EditorDocument& document)
{
    return EntityReferenceFilter{ .Admits = [joint, &document](const EntityReferenceSubject& subject) {
        const bool itself = &subject.Document == &document && subject.Entity == joint;
        return !itself && CanHoldJoint(subject.Document.GetScene(), subject.Entity);
    } };
}

PropertyNode EndRow(std::string_view key, std::string label, const PersistableRef& end, std::string tooltip)
{
    return EntityReferenceProperty(std::string(key), std::move(label),
                                   end.Target.IsValid() ? PersistentEntityIdToString(end.Target) : std::string{},
                                   "The world", std::move(tooltip));
}

PropertyNode MotorTargetRow(const PhysicsJoint& joint)
{
    const bool hinge = joint.Kind == JointKind::Hinge;
    const bool speed = joint.MotorMode == JointMotorMode::Velocity;
    const double shown = hinge ? ToDegrees(static_cast<double>(joint.MotorTarget)) : joint.MotorTarget;
    const std::string_view unit = hinge ? "Degrees" : "Metres";
    return NumberProperty(std::string(kMotorTarget), speed ? "Motor speed" : "Motor goes to", shown, 0.0, -1.0,
                          hinge ? 1.0 : 0.05,
                          std::string(unit) + (speed ? " a second. Zero is a brake." : " from where it was placed."));
}

void DrawFrame(ViewportAffordanceOutput& output, const Transform3f& pose, JointKind kind, Vec4 colour)
{
    const Vec3d at = pose.Position;
    for (const Vec3d axis : { pose.Right(), pose.Up(), pose.Forward() })
        AppendLine(output, at - axis * kAnchorMark, at + axis * kAnchorMark, colour);
    if (kind == JointKind::Hinge || kind == JointKind::Slider || kind == JointKind::SwingTwist)
        AppendArrow(output, at - pose.Up() * kAxisHalfLength, at + pose.Up() * kAxisHalfLength, pose.Right(), colour);
}

// The cone the joint may lean in, as a rim and four lines from its point.
void DrawSwing(ViewportAffordanceOutput& output, const Transform3f& pose, float swing, Vec4 colour)
{
    const WireCircle rim{ .Centre = pose.Position + pose.Up() * (std::cos(swing) * kJointLimitRadius),
                          .Zero = pose.Right(),
                          .Quarter = pose.Up().Cross(pose.Right()),
                          .Radius = std::sin(swing) * kJointLimitRadius };
    AppendArc(output.Lines, rim, 0.0f, 2.0f * std::numbers::pi_v<float>, colour, EditorTheme::OverlayLinePixels);
    for (const Vec3d side : { rim.Zero, -rim.Zero, rim.Quarter, -rim.Quarter })
        AppendLine(output, pose.Position, rim.Centre + side * rim.Radius, colour);
}

void DrawLimits(ViewportAffordanceOutput& output, const Transform3f& pose, const PhysicsJoint& joint, Vec4 colour)
{
    const Vec3d at = pose.Position;
    const Vec3d up = pose.Up();
    const Vec3d right = pose.Right();
    if (joint.Kind == JointKind::Hinge)
    {
        const Vec3d quarter = up.Cross(right);
        AppendArc(output.Lines, { at, right, quarter, kJointLimitRadius }, joint.MinAngle, joint.MaxAngle, colour,
                  EditorTheme::OverlayLinePixels);
        for (const float angle : { joint.MinAngle, 0.0f, joint.MaxAngle })
            AppendLine(output, at, at + (right * std::cos(angle) + quarter * std::sin(angle)) * kJointLimitRadius,
                       colour);
    }
    if (joint.Kind == JointKind::Slider)
    {
        AppendLine(output, at + up * joint.MinPosition, at + up * joint.MaxPosition, colour, 2.0f);
        for (const float position : { joint.MinPosition, joint.MaxPosition })
            AppendLine(output, at + up * position - right * kTrackTick, at + up * position + right * kTrackTick, colour);
    }
    if (joint.Kind == JointKind::SwingTwist)
        DrawSwing(output, pose, joint.MaxSwing, colour);
}

Vec3d TiePoint(const Transform3f& joint, const PlacedJointEnd& end, const Vec3d& offset)
{
    return (end.IsWorld() ? joint : end.Pose).TransformPoint(offset);
}

void DrawEnds(ViewportAffordanceOutput& output, const Transform3f& pose, const PhysicsJoint& joint,
              const std::optional<PlacedJointEnd>& a, const std::optional<PlacedJointEnd>& b, Vec4 colour)
{
    const bool roped = joint.Kind == JointKind::Distance || joint.Kind == JointKind::Pulley;
    if (!roped)
    {
        for (const std::optional<PlacedJointEnd>* end : { &a, &b })
            if (end->has_value() && !(*end)->IsWorld())
                AppendLine(output, pose.Position, (*end)->Pose.Position, colour);
        return;
    }
    if (!a || !b)
        return;
    const Vec3d tieA = TiePoint(pose, *a, joint.OffsetA);
    const Vec3d tieB = TiePoint(pose, *b, joint.OffsetB);
    if (joint.Kind == JointKind::Distance)
    {
        AppendLine(output, tieA, tieB, colour, 2.0f);
        return;
    }
    const Vec3d second = pose.TransformPoint(joint.SecondWheel);
    AppendLine(output, tieA, pose.Position, colour, 2.0f);
    AppendLine(output, pose.Position, second, colour, 2.0f);
    AppendLine(output, second, tieB, colour, 2.0f);
}

class JointEditorAdapter final : public IEditorComponentAdapter
{
public:
    ComponentTypeId Type() const override { return ResolveComponentTypeId<PhysicsJoint>(); }

    bool AuthorsViewportAffordances() const override { return true; }

    void BuildViewport(const EditorComponentContext& context, ViewportAffordanceOutput& output) const override
    {
        const PhysicsJoint* joint = JointOn(context.Scene, context.Entity);
        if (joint == nullptr)
            return;
        const Vec4 colour = context.Selected ? EditorTheme::Selection : EditorTheme::ColliderEdge;
        DrawFrame(output, context.Transform, joint->Kind, colour);
        DrawLimits(output, context.Transform, *joint, colour);
        DrawEnds(output, context.Transform, *joint, LookUpJointEnd(context.World, joint->A).End,
                 LookUpJointEnd(context.World, joint->B).End, colour);
    }

    bool AuthorsInspectorRows() const override { return true; }
    bool InspectorRowsFollowFields() const override { return true; }

    bool ShowsField(const EditorComponentInspectorContext& context, std::string_view field) const override
    {
        const PhysicsJoint* joint = JointOn(context.Scene, context.Entity);
        const FieldUse* use = std::ranges::find(kUses, field, &FieldUse::Field);
        return joint == nullptr || use == std::ranges::end(kUses) || (use->Kinds & Bit(joint->Kind)) != 0;
    }

    std::vector<PropertyNode> InspectorNodes(const EditorComponentInspectorContext& context) const override
    {
        const PhysicsJoint* joint = JointOn(context.Scene, context.Entity);
        if (joint == nullptr)
            return {};
        std::vector<PropertyNode> nodes{
            EndRow(kEndA, "End A", joint->A,
                   "What the other end moves against, such as a door's frame. Only things with a collider are "
                   "offered. A joint does not pass through a portal."),
            EndRow(kEndB, "End B", joint->B,
                   "What moves, such as a door. Only things with a collider are offered. A joint does not pass "
                   "through a portal."),
        };
        if (HasMotor(joint->Kind) && joint->MotorMode != JointMotorMode::Off)
            nodes.push_back(MotorTargetRow(*joint));
        AppendValidationNotes(nodes, context.World.ValidationRecords(), ContentRiskSourceKind::Entity,
                              context.Scene.PersistentIdOf(context.Entity).Value, "The joint holds");
        return nodes;
    }

    std::optional<EntityReferenceFilter> ReferenceFilter(const EditorComponentInspectorContext& context,
                                                         std::string_view key) const override
    {
        return key == kEndA || key == kEndB ? std::optional(BodiesOtherThan(context.Entity, context.Document))
                                            : std::nullopt;
    }

    PropertyEditResult SetInspectorValue(EditorComponentInspectorContext& context, std::string_view key,
                                         std::string_view value) const override
    {
        const PhysicsJoint* joint = JointOn(context.Scene, context.Entity);
        if (joint == nullptr)
            return PropertyEditResult::Gone;
        PhysicsJoint after = *joint;
        if (key == kEndA || key == kEndB)
        {
            PersistableRef end;
            if (!value.empty())
            {
                const std::optional<PersistentEntityId> target = PersistentEntityIdFromString(value);
                if (!target
                    || !AdmittedEntityReference(context.World, BodiesOtherThan(context.Entity, context.Document), *target))
                    return PropertyEditResult::Refused;
                end.Target = *target;
            }
            (key == kEndA ? after.A : after.B) = end;
        }
        else if (key == kMotorTarget)
        {
            const std::optional<double> target = ParseNumber(value);
            if (!target)
                return PropertyEditResult::Refused;
            after.MotorTarget = static_cast<float>(after.Kind == JointKind::Hinge ? ToRadians(*target) : *target);
        }
        else
            return PropertyEditResult::Gone;
        return after == *joint ? PropertyEditResult::Unchanged : CommitComponentValue(context, *joint, after);
    }
};
} // namespace

std::unique_ptr<IEditorComponentAdapter> MakeJointEditorAdapter()
{
    return std::make_unique<JointEditorAdapter>();
}
