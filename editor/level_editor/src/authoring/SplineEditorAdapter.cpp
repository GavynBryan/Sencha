#include "authoring/SplineEditorAdapter.h"

#include "EditorTheme.h"
#include "authoring/AffordanceStrokes.h"
#include "authoring/EntityValueTransaction.h"
#include "commands/CommandStack.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/SplineAuthoring.h"
#include "document/commands/ValueCommand.h"
#include "properties/PropertyMoveVerbs.h"
#include "properties/PropertyTree.h"
#include "properties/SettingProperties.h"

#include <ecs/World.h>
#include <math/Angle.h>
#include <math/Quat.h>
#include <spline/Spline.h>

#include <cstddef>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
constexpr std::string_view kClosed = "closed";
constexpr std::string_view kPoints = "points";
constexpr std::string_view kPoint = "points.";
constexpr double kRollStep = 5.0; // degrees
constexpr float kPointPixels = 8.0f;
constexpr float kHandlePixels = 5.0f;
constexpr float kRollReachDp = 44.0f;
constexpr double kArrowLength = 0.5; // metres

PropertyNode PointRow(const SplineKnot& knot, std::size_t index, std::size_t count)
{
    const std::string key = std::format("{}{}", kPoint, index);
    PropertyNode row = GroupProperty(
        key, std::format("Point {}", index + 1),
        { VectorProperty(key + ".position", "Position", knot.Position, "Metres from the entity, turned as it is."),
          VectorProperty(key + ".arrive", "Arrive handle", knot.Arrive,
                         "From the point, where the curve comes from. With no handles the curve runs straight."),
          VectorProperty(key + ".leave", "Leave handle", knot.Leave,
                         "From the point, where the curve goes. Opposite the arrive handle, it passes without a corner."),
          NumberProperty(key + ".roll", "Roll", knot.RollDegrees, 0.0, -1.0, kRollStep,
                         "Degrees it is turned about the way it goes, clockwise seen along it.") });
    row.Descriptor.Folded = true;
    AppendMoveVerbs(row.Descriptor.Verbs, index, count);
    row.Descriptor.Verbs.push_back({ .Id = "remove", .Label = "Remove point", .Removes = true });
    return row;
}

PropertyEditResult SetPoint(SplineKnot& knot, std::string_view field, std::string_view value)
{
    if (field == "roll")
    {
        const std::optional<double> roll = ParseNumber(value);
        if (!roll)
            return PropertyEditResult::Refused;
        knot.RollDegrees = static_cast<float>(*roll);
        return PropertyEditResult::Applied;
    }
    Vec3d SplineKnot::* const edited = field == "position" ? &SplineKnot::Position
                                     : field == "arrive"   ? &SplineKnot::Arrive
                                     : field == "leave"    ? &SplineKnot::Leave
                                                           : nullptr;
    if (edited == nullptr)
        return PropertyEditResult::Gone;
    const std::optional<Vec3d> vector = ParseVec3(value);
    if (!vector)
        return PropertyEditResult::Refused;
    knot.*edited = *vector;
    return PropertyEditResult::Applied;
}

PropertyEditResult ActOnPoint(std::vector<SplineKnot>& knots, std::size_t index, std::string_view verb)
{
    if (verb == "remove")
    {
        knots.erase(knots.begin() + static_cast<std::ptrdiff_t>(index));
        return PropertyEditResult::Applied;
    }
    const int places = MoveVerbPlaces(verb);
    const std::size_t to = index + static_cast<std::size_t>(places);
    if (places == 0 || to >= knots.size())
        return PropertyEditResult::Refused;
    std::swap(knots[index], knots[to]);
    return PropertyEditResult::Applied;
}

// One past what a curve can be made through stays where it was.
SplineForm KeptWithinReach(const SplineForm& before, SplineForm after)
{
    return IsWithinReach(after) ? std::move(after) : before;
}

PointEditTarget GripTarget(const EditorComponentContext& context, const SplineForm& spline, const SplineGrip& grip)
{
    PointEditTarget target{ .World = context.Transform.TransformPoint(SplineGripPlace(spline, grip)),
                            .Pixels = grip.Part == SplineGripPart::Point ? kPointPixels : kHandlePixels,
                            .BeginEdit = [context, spline, grip] {
                                const auto drag = [toWorld = context.Transform, grip](const SplineForm& before,
                                                                                      const DraggedPoint& dragged) {
                                    return KeptWithinReach(before,
                                                           WithGripAt(before, grip, toWorld.InverseTransformPoint(dragged.Place),
                                                                      dragged.Alone));
                                };
                                return std::make_unique<EntityValueTransaction<DraggedPoint, SplineForm>>(context, spline, drag,
                                                                                                          WriteSplineForm);
                            },
                            .Remove = {} };
    if (grip.Part == SplineGripPart::Point)
        target.Remove = [context, spline, knot = grip.Knot] {
            context.Commands.Execute(MakeEntityValueCommand(context.Entity, spline, WithoutPoint(spline, knot),
                                                            WriteSplineForm, context.Document));
        };
    return target;
}

void DrawPath(const EditorComponentContext& context, const SplineForm& spline, const Vec4& colour,
              ViewportAffordanceOutput& output)
{
    for (std::size_t stretch = 0; stretch < SplineStretchCount(spline); ++stretch)
    {
        auto places = SplineStretchLines(SplineStretchAt(spline, stretch));
        for (Vec3d& place : places)
            place = context.Transform.TransformPoint(place);
        for (std::size_t i = 1; i < places.size(); ++i)
        {
            AppendLine(output, places[i - 1], places[i], colour, 2.0f);
            output.PickLines.push_back({ context.Entity, places[i - 1], places[i] });
        }
    }
}

// Which way it goes, and which way up it is there, halfway along.
void DrawWay(const Transform3f& toWorld, const CubicSpline& curve, const Vec4& colour, ViewportAffordanceOutput& output)
{
    if (curve.Length() <= 0.0)
        return;
    const SplinePoint middle = curve.At(curve.Length() * 0.5);
    const Vec3d tip = toWorld.TransformPoint(middle.Position);
    const Vec3d way = toWorld.TransformVector(middle.Direction);
    AppendArrow(output, tip - way * static_cast<float>(kArrowLength), tip,
                toWorld.TransformVector(middle.Direction.Cross(middle.Up)), colour);
}

ValueHandle RollHandle(const EditorComponentContext& context, const SplineForm& spline, const CubicSpline& curve,
                       std::size_t knot)
{
    const SplinePoint at = curve.At(curve.DistanceOfKnot(knot));
    const float roll = spline.Knots[knot].RollDegrees;
    const Vec3d level = Quatf::FromAxisAngle(at.Direction, -ToRadians(roll)).RotateVector(at.Up);
    return { .Key = std::format("{}{}.roll", kPoint, knot),
             .Label = "Roll",
             .Shape = TurnDial{ .Centre = context.Transform.TransformPoint(at.Position),
                                .Axis = context.Transform.Rotation.RotateVector(at.Direction),
                                .Zero = context.Transform.Rotation.RotateVector(level),
                                .Value = roll,
                                .ReachDp = kRollReachDp },
             .BeginEdit = [context, spline, knot] {
                 const auto turn = [knot](const SplineForm& before, float degrees) {
                     SplineForm after = before;
                     after.Knots[knot].RollDegrees = degrees;
                     return KeptWithinReach(before, std::move(after));
                 };
                 return std::make_unique<EntityValueTransaction<float, SplineForm>>(context, spline, turn, WriteSplineForm);
             } };
}

class SplineEditorAdapter final : public IEditorComponentAdapter
{
public:
    ComponentTypeId Type() const override { return ResolveComponentTypeId<Spline>(); }

    bool AuthorsViewportAffordances() const override { return true; }

    void BuildViewport(const EditorComponentContext& context, ViewportAffordanceOutput& output) const override
    {
        const World& world = context.Scene.GetRegistry().Components;
        const std::optional<SplineForm> spline = SplineFormOf(world, context.Entity);
        if (!spline)
            return;
        const Vec4& colour = context.Selected ? EditorTheme::Selection : EditorTheme::SplineEdge;
        DrawPath(context, *spline, colour, output);
        if (!context.Selected)
            return;
        DrawWay(context.Transform, *SplineCurveOf(world, context.Entity), colour, output);
        for (const SplineGrip& grip : SplineGrips(*spline))
        {
            output.Points.push_back(GripTarget(context, *spline, grip));
            if (grip.Part != SplineGripPart::Point)
                AppendLine(output, context.Transform.TransformPoint(spline->Knots[grip.Knot].Position),
                           output.Points.back().World, EditorTheme::Handle);
        }
    }

    std::vector<ValueHandle> Handles(const EditorComponentContext& context) const override
    {
        const World& world = context.Scene.GetRegistry().Components;
        const std::optional<SplineForm> spline = SplineFormOf(world, context.Entity);
        const CubicSpline* curve = SplineCurveOf(world, context.Entity);
        std::vector<ValueHandle> handles;
        if (spline && curve != nullptr && curve->Length() > 0.0)
            for (std::size_t knot = 0; knot < spline->Knots.size(); ++knot)
                handles.push_back(RollHandle(context, *spline, *curve, knot));
        return handles;
    }

    bool AuthorsInspectorRows() const override { return true; }

    std::vector<PropertyNode> InspectorNodes(const EditorComponentInspectorContext& context) const override
    {
        const std::optional<SplineForm> spline = SplineFormOf(context.Scene.GetRegistry().Components, context.Entity);
        if (!spline)
            return {};
        PropertyNode points = GroupProperty(std::string(kPoints), "Points");
        points.Descriptor.Verbs.push_back({ .Id = "add", .Label = "Add point" });
        for (std::size_t i = 0; i < spline->Knots.size(); ++i)
            points.Children.push_back(PointRow(spline->Knots[i], i, spline->Knots.size()));
        return { ToggleProperty(std::string(kClosed), "Closed", spline->Closed,
                                "Runs on from the last point back to the first."),
                 std::move(points) };
    }

    PropertyEditResult SetInspectorValue(EditorComponentInspectorContext& context, std::string_view key,
                                         std::string_view value) const override
    {
        return Edit(context, [&](SplineForm& spline) {
            if (key == kClosed)
            {
                const std::optional<bool> closed = ParseToggle(value);
                spline.Closed = closed.value_or(spline.Closed);
                return closed ? PropertyEditResult::Applied : PropertyEditResult::Refused;
            }
            const std::optional<PropertyKeyIndex> point = ParsePropertyKeyIndex(key, kPoint);
            if (!point || point->Index >= spline.Knots.size())
                return PropertyEditResult::Gone;
            SplineKnot& knot = spline.Knots[point->Index];
            const PropertyEditResult result = SetPoint(knot, point->Rest, value);
            return IsWithinReach(knot) ? result : PropertyEditResult::Refused;
        });
    }

    PropertyEditResult ActInspector(EditorComponentInspectorContext& context, std::string_view key,
                                    std::string_view verb, std::string_view) const override
    {
        return Edit(context, [&](SplineForm& spline) {
            if (key == kPoints && verb == "add")
            {
                spline = WithPointAfterLast(std::move(spline));
                return IsWithinReach(spline) ? PropertyEditResult::Applied : PropertyEditResult::Refused;
            }
            const std::optional<PropertyKeyIndex> point = ParsePropertyKeyIndex(key, kPoint);
            return point && point->Index < spline.Knots.size() ? ActOnPoint(spline.Knots, point->Index, verb)
                                                               : PropertyEditResult::Gone;
        });
    }

private:
    template <typename Change>
    static PropertyEditResult Edit(EditorComponentInspectorContext& context, Change&& change)
    {
        std::optional<SplineForm> before = SplineFormOf(context.Scene.GetRegistry().Components, context.Entity);
        if (!before)
            return PropertyEditResult::Gone;
        SplineForm after = *before;
        if (const PropertyEditResult result = change(after); result != PropertyEditResult::Applied)
            return result;
        if (after == *before)
            return PropertyEditResult::Unchanged;
        context.Commands.Execute(MakeEntityValueCommand(
            context.Entity, std::move(*before), std::move(after), WriteSplineForm, context.Document));
        return PropertyEditResult::Applied;
    }
};
} // namespace

std::unique_ptr<IEditorComponentAdapter> MakeSplineEditorAdapter()
{
    return std::make_unique<SplineEditorAdapter>();
}
