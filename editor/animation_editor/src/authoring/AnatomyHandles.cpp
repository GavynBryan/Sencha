#include "authoring/AnatomyHandles.h"

#include "authoring/AnatomyCharacter.h"
#include "authoring/AnatomyJointDrawing.h"
#include "authoring/AnatomyNames.h"
#include "authoring/AnatomyPlacement.h"
#include "authoring/AnatomyReading.h"
#include "handles/CollisionShapeHandles.h"

#include <math/Angle.h>

#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace
{
constexpr float kWidestLean = 180.0f; // degrees
constexpr std::string_view kLeanKey = "joint:lean";
constexpr std::string_view kLeanAcrossKey = "joint:lean_across";
constexpr std::string_view kMostTurnKey = "joint:max";
constexpr std::string_view kLeastTurnKey = "joint:min";
// Of the twist's knobs, the lower one stands out on the band, clear of the upper.
constexpr float kLowerTwistReach = 1.2f;

ValueHandle Handle(std::string key, std::string label, HandleShape shape, const BeginPartChange& begin,
                   std::function<void(AnatomyPart&, float)> set)
{
    return { .Key = std::move(key), .Label = std::move(label), .Shape = std::move(shape),
             .BeginEdit = [begin, set = std::move(set)] { return begin(set); } };
}

// What dragging one of a shape's lengths does to the part.
std::string DoneByDragging(std::string_view length)
{
    if (length == "Radius")
        return "Thicker or thinner";
    if (length == "Width")
        return "Wider or narrower";
    return length == "Depth" ? "Deeper or shallower" : "Longer or shorter";
}

void AppendShapeHandles(const AnatomyPart& part, std::size_t shape, const Transform3f& frame,
                        const BeginPartChange& begin, std::vector<ValueHandle>& handles)
{
    for (PlacedShapeHandle& placed : CollisionShapeHandles(part.Shapes[shape].Shape, frame))
        handles.push_back(Handle(std::format("shape{}:{}", shape, placed.Key), DoneByDragging(placed.Label),
                                 std::move(placed.Shape), begin,
                                 [shape, reshape = std::move(placed.Reshape)](AnatomyPart& changed, float metres) {
                                     changed.Shapes[shape].Shape = reshape(changed.Shapes[shape].Shape, metres);
                                 }));
}

std::function<void(AnatomyPart&, float)> SettingLimit(float AnatomyJoint::* limit)
{
    return [limit](AnatomyPart& changed, float degrees) { SetJointLimit(changed.Joint, limit, ToRadians(degrees)); };
}

// The knobs of the two limits of a turn about the joint's axis, laid out as `edges` but for the value and its side.
void AppendTurnHandles(const AnatomyJoint& allowed, std::string_view does, const TurnLimit& edges,
                       const BeginPartChange& begin, std::vector<ValueHandle>& handles)
{
    const auto edge = [&](float side, float AnatomyJoint::* limit) {
        TurnLimit shape = edges;
        shape.Side = side;
        shape.Value = ToDegrees(allowed.*limit);
        return shape;
    };
    handles.push_back(Handle(std::string(kMostTurnKey), std::format("{} this far", does), edge(1.0f, &AnatomyJoint::MaxTurn), begin,
                             SettingLimit(&AnatomyJoint::MaxTurn)));
    handles.push_back(Handle(std::string(kLeastTurnKey), std::format("{} back this far", does), edge(-1.0f, &AnatomyJoint::MinTurn),
                             begin, SettingLimit(&AnatomyJoint::MinTurn)));
}

// A cone's two widths, and how far it twists.
void AppendConeHandles(const PlacedJoint& joint, const AnatomyJoint& allowed, const LeanNames& leans,
                       const PixelProjection& view, const BeginPartChange& begin, std::vector<ValueHandle>& handles)
{
    const float length = ShownLimbLength(joint, view);
    const auto width = [&](std::string_view key, std::string_view way, const Vec3d& across,
                           float AnatomyJoint::* limit) {
        return Handle(std::string(key), std::format("Leans {}, each way", way),
                      AngleFan{ .Apex = joint.Centre, .Axis = joint.Axis, .Across = across, .EdgeLength = length,
                                .Value = ToDegrees(allowed.*limit), .Largest = kWidestLean, .Outlined = false },
                      begin, SettingLimit(limit));
    };
    handles.push_back(width(kLeanKey, leans.Toward, joint.Zero, &AnatomyJoint::Swing));
    handles.push_back(width(kLeanAcrossKey, leans.Across, joint.Axis.Cross(joint.Zero), &AnatomyJoint::SwingAcross));
    const WireCircle twist = TwistCircleOf(joint, view);
    AppendTurnHandles(allowed, "Twists",
                      { .Centre = twist.Centre, .Axis = joint.Axis, .Zero = joint.Zero, .Radius = twist.Radius,
                        .LowerReach = kLowerTwistReach, .Outlined = false },
                      begin, handles);
}
} // namespace

std::vector<ValueHandle> HandlesOfPart(const PosedCharacter& posed, const AnatomyReading& reading, std::size_t part,
                                       std::size_t shape, const PixelProjection& view, const BeginPartChange& begin)
{
    std::vector<ValueHandle> handles;
    const AnatomyPart& at = reading.Body.Parts[part];
    if (!reading.Bones[part])
        return handles;
    if (shape < at.Shapes.size())
        AppendShapeHandles(at, shape, posed.BoneFrame(*reading.Bones[part]), begin, handles);
    const std::optional<PlacedJoint> joint = PlaceJoint(posed, reading, part);
    if (!joint || at.Joint.Kind == AnatomyJointKind::Stiff)
        return handles;
    if (at.Joint.Kind == AnatomyJointKind::Hinge)
        AppendTurnHandles(at.Joint, "Bends",
                          { .Centre = joint->Centre, .Axis = joint->Axis, .Zero = joint->Zero,
                            .Radius = ShownLimbLength(*joint, view), .Outlined = false },
                          begin, handles);
    else
        AppendConeHandles(*joint, at.Joint,
                          LeanNamesOf(posed.Character.Bound[*reading.Bones[part]].Rotation, at.Joint), view, begin,
                          handles);
    return handles;
}

std::optional<JointKnob> JointKnobOfKey(std::string_view key)
{
    if (key == kLeanKey)
        return JointKnob::Lean;
    if (key == kLeanAcrossKey)
        return JointKnob::LeanAcross;
    return key == kMostTurnKey || key == kLeastTurnKey ? std::optional(JointKnob::Turn) : std::nullopt;
}
