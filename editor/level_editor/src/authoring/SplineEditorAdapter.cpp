#include "authoring/SplineEditorAdapter.h"

#include "commands/CommandStack.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/commands/ValueCommand.h"
#include "properties/PropertyMoveVerbs.h"
#include "properties/PropertyTree.h"
#include "properties/SettingProperties.h"

#include <ecs/World.h>
#include <spline/Spline.h>

#include <cstddef>
#include <format>
#include <optional>
#include <span>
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
constexpr Vec3d kFirstStretch{ 0.0f, 0.0f, -2.0f };

struct SplineForm
{
    std::vector<SplineKnot> Knots;
    bool Closed = false;

    bool operator==(const SplineForm&) const = default;
};

std::optional<SplineForm> SplineOn(const World& world, EntityId entity)
{
    const Spline* spline = world.TryGetIfRegistered<Spline>(entity);
    if (spline == nullptr)
        return std::nullopt;
    const std::span<const SplineKnot> knots = SplineKnotsOf(world, entity);
    return SplineForm{ .Knots = { knots.begin(), knots.end() }, .Closed = spline->Closed };
}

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

// On from the last, as far as the last is from the one before.
SplineKnot PointAfter(std::span<const SplineKnot> knots)
{
    if (knots.empty())
        return {};
    const Vec3d stretch = knots.size() > 1 ? knots.back().Position - knots[knots.size() - 2].Position : kFirstStretch;
    return { .Position = knots.back().Position + stretch };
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

class SplineEditorAdapter final : public IEditorComponentAdapter
{
public:
    ComponentTypeId Type() const override { return ResolveComponentTypeId<Spline>(); }
    bool AuthorsInspectorRows() const override { return true; }

    std::vector<PropertyNode> InspectorNodes(const EditorComponentInspectorContext& context) const override
    {
        const std::optional<SplineForm> spline = SplineOn(context.Scene.GetRegistry().Components, context.Entity);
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
                spline.Knots.push_back(PointAfter(spline.Knots));
                return IsWithinReach(spline.Knots.back()) ? PropertyEditResult::Applied : PropertyEditResult::Refused;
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
        std::optional<SplineForm> before = SplineOn(context.Scene.GetRegistry().Components, context.Entity);
        if (!before)
            return PropertyEditResult::Gone;
        SplineForm after = *before;
        if (const PropertyEditResult result = change(after); result != PropertyEditResult::Applied)
            return result;
        if (after == *before)
            return PropertyEditResult::Unchanged;
        context.Commands.Execute(MakeEntityValueCommand(
            context.Entity, std::move(*before), std::move(after),
            [](EditorScene& scene, EntityId entity, const SplineForm& spline) {
                SetSpline(scene.GetRegistry().Components, entity, spline.Knots, spline.Closed);
            },
            context.Document));
        return PropertyEditResult::Applied;
    }
};
} // namespace

std::unique_ptr<IEditorComponentAdapter> MakeSplineEditorAdapter()
{
    return std::make_unique<SplineEditorAdapter>();
}
