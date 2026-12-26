#include "authoring/AnatomyShapeProperties.h"

#include "authoring/AnatomyAuthoring.h"
#include "authoring/AnatomyNumberEdits.h"
#include "authoring/AnatomyRoom.h"

#include "presenters/PropertySheet.h"
#include "properties/CollisionShapeProperties.h"
#include "properties/SettingProperties.h"

#include <format>
#include <optional>
#include <string>
#include <utility>

namespace
{
constexpr std::string_view kShape = "shape.";

AnatomyNumberChange ShapeNumber(std::size_t shape, std::string_view key, std::string_view value)
{
    return [=](const AnatomyPart& before) -> std::optional<AnatomyPartChange> {
        if (shape >= before.Shapes.size())
            return std::nullopt;
        CollisionShape reshaped = before.Shapes[shape].Shape;
        if (SetCollisionShapeProperty(reshaped, key.substr(kShape.size()), value) != PropertyEditResult::Applied)
            return std::nullopt;
        return [shape, reshaped](AnatomyPart& changed) { changed.Shapes[shape].Shape = reshaped; };
    };
}

PropertyNode ShapeNumbers(const CollisionShape& shape)
{
    PropertyNode numbers = GroupProperty("numbers.shape", "Numbers", CollisionShapeProperties(shape));
    numbers.Descriptor.Folded = true;
    for (PropertyNode& node : numbers.Children)
        node.Key = std::string(kShape) + node.Key;
    return numbers;
}
} // namespace

PropertyNode AnatomyShapeProperties::Splitting(std::size_t part) const
{
    const AnatomyReading& reading = Body.Reading();
    const std::optional<std::size_t> guess = reading.Bones[part] ? reading.Guess.PartOn(*reading.Bones[part])
                                                                 : std::nullopt;
    const bool wanted = reading.Body.Parts[part].Shapes.size() == 1 && guess
                     && reading.Guess.Parts[*guess].BetterInTwo;
    if (const std::size_t added = ShapesSplittingAdds(Body.Character(), reading.Body, part, Body.Sides);
        added > RoomForShapes(reading.Body))
        return NoteProperty("split", "Split in two", WhyNoRoomForShapes(reading.Body, added));
    PropertyNode node = NoteProperty("split", "", wanted ? "Two would follow this limb better." : "");
    node.Descriptor.Tooltip = "Makes two of the shape, each fitted to its half.";
    node.Descriptor.Verbs = { { .Id = "split", .Label = "Split in Two" } };
    return node;
}

std::vector<PropertyNode> AnatomyShapeProperties::Nodes() const
{
    const std::optional<std::size_t> part = Body.PickedPart();
    if (!part)
        return {};
    const std::vector<AnatomyShape>& shapes = Body.Reading().Body.Parts[*part].Shapes;
    if (shapes.empty())
        return {};
    std::vector<PropertyNode> nodes;
    if (shapes.size() > 1)
    {
        nodes.push_back(NoteProperty("shape", "Picked", std::format("{} of {}", Body.PickedShape() + 1, shapes.size())));
        nodes.back().Descriptor.Tooltip = "Click the part again for the shape behind.";
        nodes.back().Descriptor.Verbs = { { .Id = std::string(kPreviousVerb), .Label = "The one before" },
                                          { .Id = std::string(kNextVerb), .Label = "The next" } };
    }
    nodes.push_back(Splitting(*part));
    if (shapes.size() > 1)
    {
        nodes.push_back(NoteProperty("remove", "", ""));
        nodes.back().Descriptor.Verbs = { { .Id = "remove", .Label = "Remove This Shape" } };
    }
    nodes.push_back(ShapeNumbers(shapes[Body.PickedShape()].Shape));
    return nodes;
}

bool AnatomyShapeProperties::BeginEdit(std::string_view key)
{
    return key.starts_with(kShape) && Body.PickedPart() && Body.Editing.Begin();
}

PropertyEditResult AnatomyShapeProperties::PreviewEdit(std::string_view key, std::string_view value)
{
    return key.starts_with(kShape) ? PreviewAnatomyNumber(Body, ShapeNumber(Body.PickedShape(), key, value))
                                   : PropertyEditResult::Gone;
}

PropertyEditResult AnatomyShapeProperties::CommitEdit(std::string_view key, std::string_view value)
{
    return key.starts_with(kShape) ? CommitAnatomyNumber(Body, ShapeNumber(Body.PickedShape(), key, value))
                                   : PropertyEditResult::Gone;
}

void AnatomyShapeProperties::CancelEdit(std::string_view)
{
    Body.Editing.Cancel();
}

PropertyEditResult AnatomyShapeProperties::Act(std::string_view, std::string_view verb, std::string_view)
{
    const std::optional<std::size_t> part = Body.PickedPart();
    const auto stepped = [&](const AnatomyData& after) {
        return Body.Editing.Step(after) ? PropertyEditResult::Applied : PropertyEditResult::Refused;
    };
    const std::size_t count = part ? Body.Reading().Body.Parts[*part].Shapes.size() : 0;
    const std::size_t shape = Body.PickedShape();
    if (count == 0 || (count == 1 && verb != "split"))
        return PropertyEditResult::Gone;
    if (verb == "split")
        return stepped(SplitShape(Body.Character(), Body.Reading(), *part, shape, Body.Sides));
    if (verb == "remove")
        return stepped(ChangePart(Body.Character(), Body.Reading().Body, *part, [shape](AnatomyPart& changed) {
            changed.Shapes.erase(changed.Shapes.begin() + static_cast<std::ptrdiff_t>(shape));
        }, Body.Sides));
    if (verb != kPreviousVerb && verb != kNextVerb)
        return PropertyEditResult::Gone;
    Body.PickShapeBeside(verb == kNextVerb ? 1 : -1);
    return PropertyEditResult::Applied;
}
