#include "authoring/AnatomyPartProperties.h"

#include "authoring/AnatomyAuthoring.h"
#include "authoring/AnatomyChanges.h"
#include "authoring/AnatomyMirror.h"
#include "authoring/AnatomyNames.h"
#include "authoring/AnatomyWriting.h"
#include "authoring/AnimationPreviewWorkspace.h"

#include "properties/CollisionShapeProperties.h"
#include "properties/SettingProperties.h"

#include <math/Angle.h>

#include <algorithm>
#include <array>
#include <format>
#include <functional>
#include <optional>
#include <utility>

namespace
{
constexpr std::string_view kShape = "shape.";
constexpr std::string_view kTurn = "turn.";
constexpr std::array<std::string_view, 3> kBends = { "Stiff", "Hinge", "Cone" };
constexpr std::array<AnatomyJointKind, 3> kBendKinds = { AnatomyJointKind::Stiff, AnatomyJointKind::Hinge,
                                                         AnatomyJointKind::Cone };
constexpr double kMostDegrees = 180.0;

std::string BendText(AnatomyJointKind kind)
{
    switch (kind)
    {
    case AnatomyJointKind::Stiff: return "Moves as one with what it hangs from.";
    case AnatomyJointKind::Hinge:
        return "Bends one way, like a knee. The pale band is what its clips use, and the line is where it is now.";
    case AnatomyJointKind::Cone:
        return "Leans any way inside the cone, like a shoulder, and twists as far as the inner fan. "
               "The pale bands are what its clips use, and the line is where it is now.";
    }
    return {};
}

// An angle of the joint, in degrees.
struct JointAngle
{
    std::string_view Key;
    std::string_view Label;
    float AnatomyJoint::* Of;
    double Least;
    double Most;
};
constexpr std::array<JointAngle, 3> kAngles{ {
    { "lean", "Leans, degrees", &AnatomyJoint::Swing, 0.0, kMostDegrees },
    { "min", "Turns back to, degrees", &AnatomyJoint::MinTurn, -kMostDegrees, 0.0 },
    { "max", "Turns on to, degrees", &AnatomyJoint::MaxTurn, 0.0, kMostDegrees },
} };

std::string HangText(const AnatomyReading& reading, const AnatomyCharacter& character, std::size_t part)
{
    const std::int16_t held = reading.Body.Parts[part].HangsFrom;
    if (held == kHangsFromNothing)
        return part == RootPart(reading.Body) ? "Everything hangs from this part."
                                              : "Hangs from nothing. Drag its line's end onto the part it hangs from.";
    std::string text = std::format("Hangs from the {}",
                                   SpokenPartName(reading.Body.Parts[static_cast<std::size_t>(held)].Name));
    return text + (reading.HangsAgainstSkeleton(character, part) ? ", though the skeleton does not." : ".");
}

// What a property of the part, by its key, makes of it. None where the value is not one it can hold.
std::optional<AnatomyPartChange> NumberChange(const AnatomyPart& part, std::size_t shape, std::string_view key,
                                              std::string_view value)
{
    if (key.starts_with(kShape) && shape < part.Shapes.size())
    {
        CollisionShape reshaped = part.Shapes[shape].Shape;
        if (SetCollisionShapeProperty(reshaped, key.substr(kShape.size()), value) != PropertyEditResult::Applied)
            return std::nullopt;
        return [shape, reshaped](AnatomyPart& changed) { changed.Shapes[shape].Shape = reshaped; };
    }
    const auto angle = std::ranges::find_if(
        kAngles, [&](const JointAngle& one) { return key.starts_with(kTurn) && one.Key == key.substr(kTurn.size()); });
    if (angle == kAngles.end())
        return std::nullopt;
    const std::optional<double> degrees = ParseNumber(value, angle->Least, angle->Most);
    if (!degrees)
        return std::nullopt;
    return [of = angle->Of, radians = ToRadians(static_cast<float>(*degrees))](AnatomyPart& changed) {
        changed.Joint.*of = radians;
    };
}

bool IsNumber(std::string_view key)
{
    return key.starts_with(kShape) || key.starts_with(kTurn);
}
} // namespace

std::string AnatomyPartProperties::Title() const
{
    const std::optional<std::size_t> part = Body.PickedPart();
    std::string title = part ? SpokenPartName(Body.Reading().Body.Parts[*part].Name) : std::string{};
    if (!title.empty() && title.front() >= 'a' && title.front() <= 'z')
        title.front() = static_cast<char>(title.front() - 'a' + 'A');
    return title;
}

std::uint64_t AnatomyPartProperties::Revision() const
{
    const std::optional<std::size_t> part = Body.PickedPart();
    return part ? std::hash<std::string>{}(Body.Reading().Body.Parts[*part].Name) + Body.PickedShape() : 0;
}

std::vector<RegionChoice> AnatomyPartProperties::Regions(std::size_t part) const
{
    return RegionChoices(Body.Subject.KnownRegions(), Body.Workspace.Tags.Names(), PickedRegion(part));
}

std::string AnatomyPartProperties::PickedRegion(std::size_t part) const
{
    const std::vector<AnatomyShape>& shapes = Body.Reading().Body.Parts[part].Shapes;
    return shapes.empty() ? std::string{} : shapes[Body.PickedShape()].Region;
}

std::optional<std::size_t> AnatomyPartProperties::PartAcross(std::size_t part) const
{
    return Body.Sides == AnatomySides::Both
             ? OppositePart(Body.Reading().Body, Body.Character().Skeleton, Body.Character().Bound, part)
             : std::nullopt;
}

void AnatomyPartProperties::AppendShapes(std::size_t part, std::vector<PropertyNode>& nodes) const
{
    const AnatomyData& body = Body.Reading().Body;
    const std::size_t count = body.Parts[part].Shapes.size();
    if (count > 1)
    {
        nodes.push_back(NoteProperty("shape", "Shape", std::format("{} of {}. Click the part again for the next.",
                                                                   Body.PickedShape() + 1, count)));
        nodes.back().Descriptor.Verbs = { { .Id = "remove", .Label = "Remove It" } };
    }
    if (ShapeCount(body) + (PartAcross(part) ? 2 : 1) <= kMostBodyParts)
    {
        nodes.push_back(NoteProperty("split", count > 1 ? "" : "Shape", "Two follow a curved limb better than one."));
        nodes.back().Descriptor.Verbs = { { .Id = "split", .Label = "Split in Two" } };
    }
}

PropertyNode AnatomyPartProperties::Region(std::size_t part) const
{
    const std::vector<RegionChoice> regions = Regions(part);
    std::vector<std::string_view> texts;
    for (const RegionChoice& region : regions)
        texts.push_back(region.Text);
    const auto current = std::ranges::find(regions, PickedRegion(part), &RegionChoice::Tag);
    const bool one = Body.Reading().Body.Parts[part].Shapes.size() == 1;
    return ChoiceProperty("region", one ? "A hit here counts as" : "A hit on this shape counts as", texts,
                          static_cast<std::size_t>(current - regions.begin()));
}

std::vector<PropertyNode> AnatomyPartProperties::Nodes() const
{
    const std::optional<std::size_t> picked = Body.PickedPart();
    if (!picked)
        return {};
    const AnatomyReading& reading = Body.Reading();
    const std::size_t part = *picked;
    const AnatomyPart& at = reading.Body.Parts[part];
    std::vector<PropertyNode> nodes;

    nodes.push_back(NoteProperty("hangs", "Hangs", HangText(reading, Body.Character(), part)));
    if (!reading.AsGuessed[part])
    {
        PropertyNode shaped = NoteProperty("shaped", "Shaped", "By you, so the guess leaves it alone.");
        if (reading.Bones[part] && reading.Guess.PartOn(*reading.Bones[part]))
            shaped.Descriptor.Verbs = { { .Id = "guess", .Label = "Use the Guess" } };
        nodes.push_back(std::move(shaped));
    }
    if (const AnatomyProblem* problem = reading.ProblemOf(part))
        nodes.push_back(NoteProperty("problem", "Problem", problem->Text));

    if (!at.Shapes.empty())
    {
        AppendShapes(part, nodes);
        nodes.push_back(Region(part));
    }
    if (at.HangsFrom != kHangsFromNothing)
    {
        const auto kind = std::ranges::find(kBendKinds, at.Joint.Kind);
        nodes.push_back(ChoiceProperty("bends", "How it bends", kBends,
                                       static_cast<std::size_t>(kind - kBendKinds.begin())));
        nodes.push_back(NoteProperty("bending", "", BendText(at.Joint.Kind)));
    }
    nodes.push_back(ToggleProperty("mirror", "Mirror", Body.Sides == AnatomySides::Both,
                                   "What you do to one side happens to the other."));
    nodes.push_back(Numbers(part));
    return nodes;
}

PropertyNode AnatomyPartProperties::Numbers(std::size_t part) const
{
    const AnatomyData& body = Body.Reading().Body;
    const AnatomyPart& at = body.Parts[part];
    PropertyNode numbers = GroupProperty("numbers", "Numbers");
    numbers.Descriptor.Folded = true;
    if (!at.Shapes.empty())
        for (PropertyNode& node : CollisionShapeProperties(at.Shapes[Body.PickedShape()].Shape))
        {
            node.Key = std::string(kShape) + node.Key;
            numbers.Children.push_back(std::move(node));
        }
    for (const JointAngle& angle : kAngles)
        if (at.Joint.Kind == AnatomyJointKind::Cone
            || (at.Joint.Kind == AnatomyJointKind::Hinge && angle.Of != &AnatomyJoint::Swing))
            numbers.Children.push_back(NumberProperty(std::string(kTurn) + std::string(angle.Key), std::string(angle.Label),
                                                      ToDegrees(at.Joint.*angle.Of), angle.Least, angle.Most, 1.0));
    numbers.Children.push_back(NoteProperty("bone", "Bone", at.Bone));

    std::vector<std::string_view> holders;
    std::size_t current = 0;
    for (std::size_t other = 0; other < body.Parts.size(); ++other)
    {
        if (HangsUnder(body, other, part))
            continue;
        if (static_cast<std::int16_t>(other) == at.HangsFrom)
            current = holders.size();
        holders.push_back(body.Parts[other].Name);
    }
    if (at.HangsFrom == kHangsFromNothing)
    {
        current = holders.size();
        holders.push_back("nothing");
    }
    numbers.Children.push_back(ChoiceProperty("holder", "Hangs from", holders, current));
    return numbers;
}

bool AnatomyPartProperties::BeginEdit(std::string_view key)
{
    if (!Body.PickedPart())
        return false;
    return !IsNumber(key) || Body.Editing.Begin();
}

PropertyEditResult AnatomyPartProperties::PreviewEdit(std::string_view key, std::string_view value)
{
    const std::optional<std::size_t> part = Body.PickedPart();
    if (!part)
        return PropertyEditResult::Gone;
    if (!IsNumber(key))
        return PropertyEditResult::Unchanged;
    if (!Body.Editing.IsOpen())
        return PropertyEditResult::Gone;
    const std::optional<AnatomyPartChange> change =
        NumberChange(Body.Editing.Before().Parts[*part], Body.PickedShape(), key, value);
    if (!change)
        return PropertyEditResult::Refused;
    Body.Editing.Preview(ChangePart(Body.Character(), Body.Editing.Before(), *part, *change, Body.Sides));
    return PropertyEditResult::Applied;
}

PropertyEditResult AnatomyPartProperties::CommitEdit(std::string_view key, std::string_view value)
{
    const std::optional<std::size_t> part = Body.PickedPart();
    if (!part)
        return PropertyEditResult::Gone;
    if (key == kAnatomyPartName)
        return Rename(*part, value);
    if (key == "region")
        return SetRegion(*part, value);
    if (key == "bends")
        return Bend(*part, value);
    if (key == "holder")
        return Hang(*part, value);
    if (key == "mirror")
    {
        const std::optional<bool> on = ParseToggle(value);
        if (!on)
            return PropertyEditResult::Refused;
        Body.Sides = *on ? AnatomySides::Both : AnatomySides::One;
        return PropertyEditResult::Applied;
    }
    if (!IsNumber(key) || !Body.Editing.IsOpen())
        return PropertyEditResult::Gone;
    const std::optional<AnatomyPartChange> change =
        NumberChange(Body.Editing.Before().Parts[*part], Body.PickedShape(), key, value);
    if (!change)
    {
        Body.Editing.Cancel();
        return PropertyEditResult::Refused;
    }
    Body.Editing.Commit(ChangePart(Body.Character(), Body.Editing.Before(), *part, *change, Body.Sides));
    return PropertyEditResult::Applied;
}

void AnatomyPartProperties::CancelEdit(std::string_view key)
{
    if (IsNumber(key))
        Body.Editing.Cancel();
}

PropertyEditResult AnatomyPartProperties::Act(std::string_view key, std::string_view verb, std::string_view)
{
    const std::optional<std::size_t> part = Body.PickedPart();
    if (part && (key == "shape" || key == "split"))
        return ChangeShapes(*part, verb);
    if (!part || key != "shaped" || verb != "guess")
        return PropertyEditResult::Gone;
    Body.Editing.Step(UseGuessFor(Body.Character(), Body.Reading(), *part, Body.Sides));
    return PropertyEditResult::Applied;
}

PropertyEditResult AnatomyPartProperties::Rename(std::size_t part, std::string_view name)
{
    const AnatomyData& body = Body.Reading().Body;
    const AnatomyCharacter& character = Body.Character();
    const std::string was = body.Parts[part].Name;
    const std::optional<std::size_t> across = OppositePart(body, character.Skeleton, character.Bound, part);
    std::string wanted = PartNameFrom(name);
    if (wanted.empty())
        return PropertyEditResult::Refused;
    if (across && OtherSideName(wanted) == wanted)
        wanted += IsOnTheLeft(character.Bound[*Body.Reading().Bones[part]].Position) ? "_l" : "_r";
    if (wanted == was)
        return PropertyEditResult::Unchanged;
    const bool both = across && Body.Sides == AnatomySides::Both;
    const std::string other = both ? body.Parts[*across].Name : std::string{};
    const bool renamed = Body.Editing.Write([&](AnatomyWriting& writing) {
        return writing.Rename(was, wanted) && (!both || writing.Rename(other, OtherSideName(wanted)));
    });
    if (!renamed)
        return PropertyEditResult::Refused;
    Body.Subject.Refresh();
    Body.Pick(PartNamed(Body.Reading().Body, wanted));
    return PropertyEditResult::Applied;
}

PropertyEditResult AnatomyPartProperties::ChangeShapes(std::size_t part, std::string_view verb)
{
    const std::size_t shape = Body.PickedShape();
    const AnatomyData& body = Body.Reading().Body;
    if (shape >= body.Parts[part].Shapes.size())
        return PropertyEditResult::Gone;
    if (verb == "split")
        Body.Editing.Step(SplitShape(Body.Character(), Body.Reading(), part, shape, Body.Sides));
    else if (verb == "remove" && body.Parts[part].Shapes.size() > 1)
        Body.Editing.Step(ChangePart(Body.Character(), body, part, [shape](AnatomyPart& changed) {
            changed.Shapes.erase(changed.Shapes.begin() + static_cast<std::ptrdiff_t>(shape));
        }, Body.Sides));
    else
        return PropertyEditResult::Gone;
    return PropertyEditResult::Applied;
}

PropertyEditResult AnatomyPartProperties::SetRegion(std::size_t part, std::string_view text)
{
    const std::vector<RegionChoice> regions = Regions(part);
    const auto chosen = std::ranges::find(regions, text, &RegionChoice::Text);
    const AnatomyData& body = Body.Reading().Body;
    if (chosen == regions.end() || body.Parts[part].Shapes.empty())
        return PropertyEditResult::Refused;
    Body.Editing.Step(CountHitsAs(Body.Character(), body, part, Body.PickedShape(), chosen->Tag, Body.Sides));
    return PropertyEditResult::Applied;
}

PropertyEditResult AnatomyPartProperties::Bend(std::size_t part, std::string_view kind)
{
    const std::optional<std::size_t> index = ParseChoice(kind, kBends);
    if (!index)
        return PropertyEditResult::Refused;
    if (Body.Reading().Body.Parts[part].Joint.Kind == kBendKinds[*index])
        return PropertyEditResult::Unchanged;
    Body.Editing.Step(BendPartAs(Body.Character(), Body.Reading(), part, kBendKinds[*index], Body.Sides));
    return PropertyEditResult::Applied;
}

PropertyEditResult AnatomyPartProperties::Hang(std::size_t part, std::string_view onto)
{
    const AnatomyData& body = Body.Reading().Body;
    const std::optional<std::size_t> holder = PartNamed(body, onto);
    if (!holder || HangsUnder(body, *holder, part))
        return PropertyEditResult::Refused;
    Body.Editing.Step(HangPart(Body.Character(), Body.Reading(), part, *holder, Body.Sides));
    return PropertyEditResult::Applied;
}
