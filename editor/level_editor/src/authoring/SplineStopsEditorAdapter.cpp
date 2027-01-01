#include "authoring/SplineStopsEditorAdapter.h"

#include "EditorTheme.h"
#include "authoring/AffordanceStrokes.h"
#include "authoring/EntityValueTransaction.h"
#include "authoring/WorldConnectionRows.h"
#include "data/FirstFreeKey.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/SplineStopsAuthoring.h"
#include "document/WorldDocument.h"
#include "properties/PropertyMoveVerbs.h"
#include "properties/PropertyTree.h"
#include "properties/SettingProperties.h"

#include <ecs/World.h>
#include <spline/Spline.h>

#include <algorithm>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
constexpr std::string_view kStops = "stops";
constexpr std::string_view kStop = "stops.";
constexpr float kPole = 0.6f;   // metres, which keeps its handle off the spline's own point there
constexpr float kPixels = 8.0f;
constexpr double kWaitStep = 0.5; // seconds
constexpr float kNewStopWait = 2.0f; // seconds

double MiddleOfLongestWay(const SplineStopList& stops, const CubicSpline& curve)
{
    std::vector<double> marks;
    for (const SplineStop& stop : stops)
        marks.push_back(curve.DistanceNearest(stop.Position));
    std::ranges::sort(marks);
    if (!curve.IsClosed())
    {
        marks.insert(marks.begin(), 0.0);
        marks.push_back(curve.Length());
    }
    else if (!marks.empty())
        marks.push_back(marks.front() + curve.Length()); // round to the first again
    else
        return 0.0;
    std::size_t longest = 1;
    for (std::size_t i = 2; i < marks.size(); ++i)
        if (marks[i] - marks[i - 1] > marks[longest] - marks[longest - 1])
            longest = i;
    return (marks[longest - 1] + marks[longest]) * 0.5;
}

// One more, in the middle of the longest way without one.
SplineStopList WithStopAdded(SplineStopList stops, const CubicSpline& curve)
{
    const auto isTaken = [&](const std::string& key) { return FindSplineStop(stops, key).has_value(); };
    stops.push_back({ .Key = FirstFreeKey("stop", isTaken),
                      .Position = curve.At(MiddleOfLongestWay(stops, curve)).Position,
                      .WaitSeconds = kNewStopWait });
    return stops;
}

PropertyNode StopRow(const SplineStop& stop, std::size_t index, std::size_t count)
{
    const std::string key = std::format("{}{}", kStop, index);
    PropertyNode row = GroupProperty(
        key, stop.Key,
        { TextProperty(key + ".name", "Name", stop.Key, "What a verb sends a follower to. Letters, digits, - and _."),
          VectorProperty(key + ".position", "Position", stop.Position,
                         "Metres from the entity. The stop is where the spline passes nearest."),
          NumberProperty(key + ".wait", "Wait", stop.WaitSeconds, 0.0, -1.0, kWaitStep,
                         "Seconds a follower on its own way stands here. For zero it passes by, and can still be sent here.") });
    row.Descriptor.Folded = true;
    AppendMoveVerbs(row.Descriptor.Verbs, index, count);
    row.Descriptor.Verbs.push_back({ .Id = "remove", .Label = "Remove stop", .Removes = true });
    return row;
}

bool SetPart(SplineStop& stop, std::string_view part, std::string_view value)
{
    if (part == "name")
    {
        stop.Key = std::string(value);
        return true;
    }
    if (part == "wait")
    {
        const std::optional<double> seconds = ParseNumber(value);
        stop.WaitSeconds = static_cast<float>(seconds.value_or(-1.0));
        return seconds.has_value();
    }
    const std::optional<Vec3d> position = ParseVec3(value);
    stop.Position = position.value_or(stop.Position);
    return part == "position" && position.has_value();
}

PropertyEditResult SetStop(SplineStopList& stops, std::size_t index, std::string_view part, std::string_view value)
{
    SplineStop after = stops[index];
    if (!SetPart(after, part, value) || !IsUsableStop(after))
        return PropertyEditResult::Refused;
    if (const std::optional<std::size_t> named = FindSplineStop(stops, after.Key); named && *named != index)
        return PropertyEditResult::Refused;
    stops[index] = std::move(after);
    return PropertyEditResult::Applied;
}

PropertyEditResult ActOnStop(SplineStopList& stops, std::size_t index, std::string_view verb)
{
    if (verb == "remove")
    {
        stops.erase(stops.begin() + static_cast<std::ptrdiff_t>(index));
        return PropertyEditResult::Applied;
    }
    const int places = MoveVerbPlaces(verb);
    const std::size_t to = index + static_cast<std::size_t>(places);
    if (places == 0 || to >= stops.size())
        return PropertyEditResult::Refused;
    std::swap(stops[index], stops[to]);
    return PropertyEditResult::Applied;
}

// A stop slides along its spline. These are built several times a frame, so they read the spline only once one is edited.
PointEditTarget StopHandle(const EditorComponentContext& context, std::size_t index, const Vec3d& foot, const Vec3d& top)
{
    return { .World = top,
             .Pixels = kPixels,
             .BeginEdit = [context, index, foot, top] {
                 const World& world = context.Scene.GetRegistry().Components;
                 const auto slide = [context, index, foot, top](const SplineStopList& before, const DraggedPoint& dragged) {
                     const CubicSpline* curve = SplineCurveOf(context.Scene.GetRegistry().Components, context.Entity);
                     if (curve == nullptr || dragged.Place == top)
                         return before;
                     SplineStopList after = before;
                     const Vec3d place = context.Transform.InverseTransformPoint(foot + (dragged.Place - top));
                     after[index].Position = curve->At(curve->DistanceNearest(place)).Position;
                     return after;
                 };
                 return std::make_unique<EntityValueTransaction<DraggedPoint, SplineStopList>>(
                     context, SplineStopListOf(world, context.Entity), slide, WriteSplineStops);
             },
             .Remove = [context, index] {
                 SplineStopList before = SplineStopListOf(context.Scene.GetRegistry().Components, context.Entity);
                 if (index >= before.size())
                     return;
                 SplineStopList after = before;
                 after.erase(after.begin() + static_cast<std::ptrdiff_t>(index));
                 context.Commands.Execute(
                     MakeEntityValueCommand(context.Entity, std::move(before), std::move(after), WriteSplineStops, context.Document));
             } };
}

class SplineStopsEditorAdapter final : public IEditorComponentAdapter
{
public:
    ComponentTypeId Type() const override { return ResolveComponentTypeId<SplineStops>(); }

    bool AuthorsViewportAffordances() const override { return true; }

    void BuildViewport(const EditorComponentContext& context, ViewportAffordanceOutput& output) const override
    {
        World& world = context.Scene.GetRegistry().Components;
        const CubicSpline* curve = SplineCurveOf(world, context.Entity);
        if (!context.Selected || curve == nullptr)
            return;
        const std::span<const SplineStop> stops = SplineStopsOf(world, context.Entity);
        const std::span<const SplineStopPlace> places = SplineStopStoreOf(world).PlacesOf(world, context.Entity);
        for (std::size_t i = 0; i < stops.size(); ++i)
        {
            const Vec3d foot = context.Transform.TransformPoint(curve->At(places[i].Distance).Position);
            const Vec3d top = foot + Vec3d::Up() * kPole;
            AppendLine(output, foot, top, EditorTheme::Selection, 2.0f);
            output.Labels.push_back({ .World = top + Vec3d::Up() * (kPole * 0.5f), .Color = EditorTheme::Selection, .Text = stops[i].Key });
            output.Points.push_back(StopHandle(context, i, foot, top));
        }
    }

    bool AuthorsInspectorRows() const override { return true; }

    std::vector<PropertyNode> InspectorNodes(const EditorComponentInspectorContext& context) const override
    {
        const SplineStopList stops = SplineStopListOf(context.Scene.GetRegistry().Components, context.Entity);
        PropertyNode group = GroupProperty(std::string(kStops), "Stops");
        group.Descriptor.Tooltip = "Named places on the spline of this entity, where a follower waits or is sent.";
        group.Descriptor.Verbs.push_back({ .Id = "add", .Label = "Add stop" });
        for (std::size_t i = 0; i < stops.size(); ++i)
            group.Children.push_back(StopRow(stops[i], i, stops.size()));
        std::vector<PropertyNode> nodes;
        nodes.push_back(std::move(group));
        AppendValidationNotes(nodes, context.World.ValidationRecords(), ContentRiskSourceKind::Entity,
                              context.Scene.PersistentIdOf(context.Entity).Value, "Its stops are on a spline");
        return nodes;
    }

    PropertyEditResult SetInspectorValue(EditorComponentInspectorContext& context, std::string_view key,
                                         std::string_view value) const override
    {
        return Edit(context, [&](SplineStopList& stops) {
            const std::optional<PropertyKeyIndex> stop = ParsePropertyKeyIndex(key, kStop);
            return stop && stop->Index < stops.size() ? SetStop(stops, stop->Index, stop->Rest, value) : PropertyEditResult::Gone;
        });
    }

    PropertyEditResult ActInspector(EditorComponentInspectorContext& context, std::string_view key,
                                    std::string_view verb, std::string_view) const override
    {
        return Edit(context, [&](SplineStopList& stops) {
            if (key == kStops && verb == "add")
            {
                const CubicSpline* curve = SplineCurveOf(context.Scene.GetRegistry().Components, context.Entity);
                stops = WithStopAdded(std::move(stops), curve != nullptr ? *curve : CubicSpline());
                return PropertyEditResult::Applied;
            }
            const std::optional<PropertyKeyIndex> stop = ParsePropertyKeyIndex(key, kStop);
            return stop && stop->Index < stops.size() ? ActOnStop(stops, stop->Index, verb) : PropertyEditResult::Gone;
        });
    }

private:
    template <typename Change>
    static PropertyEditResult Edit(EditorComponentInspectorContext& context, Change&& change)
    {
        SplineStopList before = SplineStopListOf(context.Scene.GetRegistry().Components, context.Entity);
        SplineStopList after = before;
        if (const PropertyEditResult result = change(after); result != PropertyEditResult::Applied)
            return result;
        if (after == before)
            return PropertyEditResult::Unchanged;
        context.Commands.Execute(
            MakeEntityValueCommand(context.Entity, std::move(before), std::move(after), WriteSplineStops, context.Document));
        return PropertyEditResult::Applied;
    }
};
} // namespace

std::unique_ptr<IEditorComponentAdapter> MakeSplineStopsEditorAdapter()
{
    return std::make_unique<SplineStopsEditorAdapter>();
}
