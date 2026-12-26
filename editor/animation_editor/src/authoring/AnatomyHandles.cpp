#include "authoring/AnatomyHandles.h"

#include "authoring/AnatomyJointDrawing.h"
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
// From the middle of the twist's dial to a knob of it, in design pixels, the oval's outside the twist's.
constexpr float kTwistKnobDp = 48.0f;
constexpr float kOvalKnobDp = 68.0f;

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

// Where the two edges of a turn about the joint's axis are drawn, in design pixels.
struct TurnLayout
{
    float AlongAxisDp = 0.0f;
    float EdgeDp = kAngleEdgeDp;
};

void AppendTurnHandles(const PlacedJoint& joint, const AnatomyJoint& allowed, std::string_view does,
                       const TurnLayout& layout, const BeginPartChange& begin, std::vector<ValueHandle>& handles)
{
    const auto edge = [&](float side, float AnatomyJoint::* limit) {
        return TurnLimit{ .Centre = joint.Centre, .Axis = joint.Axis, .Zero = joint.Zero, .Side = side,
                          .Value = ToDegrees(allowed.*limit), .AlongAxisDp = layout.AlongAxisDp,
                          .EdgeDp = layout.EdgeDp };
    };
    handles.push_back(Handle("joint:max", std::format("{} this far", does), edge(1.0f, &AnatomyJoint::MaxTurn), begin,
                             SettingLimit(&AnatomyJoint::MaxTurn)));
    handles.push_back(Handle("joint:min", std::format("{} back this far", does), edge(-1.0f, &AnatomyJoint::MinTurn),
                             begin, SettingLimit(&AnatomyJoint::MinTurn)));
}

// A cone's two widths, and which way an oval one is turned.
void AppendConeHandles(const PlacedJoint& joint, const AnatomyJoint& allowed, const BeginPartChange& begin,
                       std::vector<ValueHandle>& handles)
{
    const auto width = [&](const Vec3d& across, float AnatomyJoint::* limit) {
        return AngleFan{ .Apex = joint.Centre, .Axis = joint.Axis, .Across = across, .Value = ToDegrees(allowed.*limit),
                         .Largest = kWidestLean };
    };
    handles.push_back(Handle("joint:lean", "Leans this far", width(joint.Zero, &AnatomyJoint::Swing), begin,
                             SettingLimit(&AnatomyJoint::Swing)));
    handles.push_back(Handle("joint:lean_across", "Leans this far crosswise",
                             width(joint.Axis.Cross(joint.Zero), &AnatomyJoint::SwingAcross), begin,
                             SettingLimit(&AnatomyJoint::SwingAcross)));
    AppendTurnHandles(joint, allowed, "Twists", { .AlongAxisDp = kTwistDialAlongDp, .EdgeDp = kTwistKnobDp }, begin,
                      handles);
    if (IsRound(allowed))
        return;
    const Quatf unturned = Quatf::FromAxisAngle(joint.Axis, -OvalTurnOf(allowed));
    handles.push_back(Handle("joint:oval", "Oval turned",
                             AxisTurn{ .Centre = joint.Centre, .Axis = joint.Axis,
                                       .Zero = unturned.RotateVector(joint.Zero), .Value = ToDegrees(OvalTurnOf(allowed)),
                                       .AlongAxisDp = kTwistDialAlongDp, .EdgeDp = kOvalKnobDp },
                             begin, [](AnatomyPart& changed, float degrees) {
                                 SetOvalTurn(changed.Joint, ToRadians(degrees));
                             }));
}
} // namespace

std::vector<ValueHandle> HandlesOfPart(const PosedCharacter& posed, const AnatomyReading& reading, std::size_t part,
                                       std::size_t shape, const BeginPartChange& begin)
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
        AppendTurnHandles(*joint, at.Joint, "Bends", {}, begin, handles);
    else
        AppendConeHandles(*joint, at.Joint, begin, handles);
    return handles;
}
