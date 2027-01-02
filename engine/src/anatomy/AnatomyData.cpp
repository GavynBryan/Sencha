#include <anatomy/AnatomyData.h>

#include <anim/AnimRigData.h>
#include <core/metadata/DataSchemaFields.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <math/Angle.h>
#include <math/VecJson.h>
#include <math/geometry/3d/UnitOr.h>
#include <physics/JointFaults.h>

#include <algorithm>
#include <format>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <utility>

static_assert(kAnatomyType == kAnimRigAnatomyType);

namespace
{
using DataField::Field;

DataFieldSchema RegionField(std::string summary)
{
    return Field("region", DataFieldKind::GameplayTag, "Region", std::move(summary), false);
}

DataFieldSchema Measured(DataFieldSchema field, std::string units)
{
    field.Units = std::move(units);
    return field;
}

DataFieldSchema ShapesField()
{
    DataFieldSchema shape = DataField::Record({}, "Shape", {}, {
        DataField::Enum("type", "Type", "", {
            { "sphere", "Sphere", "" },
            { "capsule", "Capsule", "Along its own y axis" },
            { "box", "Box", "" },
        }),
        Measured(DataField::OptionalNumber("radius", "Radius", "Of a sphere or a capsule.", 0.0, 0.0), "m"),
        Measured(DataField::OptionalNumber("half_height", "Half height",
                                           "Of a capsule, from its middle to where an end starts to round.", 0.0, 0.0),
                 "m"),
        Measured(DataField::Vector("half_extents", "Half extents", "Of a box.", 3, false), "m"),
        Measured(DataField::Vector("center", "Center", "From the bone, in the bone's space.", 3, false), "m"),
        Measured(DataField::Vector("rotation", "Turn", "Pitch, yaw and roll from the bone.", 3, false), "deg"),
        RegionField("Where it differs from the part's, as a back does from a front."),
    });
    DataFieldSchema shapes = DataField::ArrayOf("shapes", "Shapes", "What a shot strikes.", std::move(shape), true);
    shapes.Editor.Widget = "cards";
    shapes.Editor.TitleKey = "type";
    shapes.MaxElements = static_cast<std::uint32_t>(kMostBodyParts);
    return shapes;
}

DataFieldSchema JointField()
{
    const auto angle = [](std::string key, std::string label, std::string summary) {
        return Measured(Field(std::move(key), DataFieldKind::Float, std::move(label), std::move(summary), false), "deg");
    };
    const auto angleOrNone = [&](std::string key, std::string label, std::string summary) {
        DataFieldSchema field = angle(std::move(key), std::move(label), std::move(summary));
        field.Default = 0.0;
        return field;
    };
    return DataField::Record("joint", "Joint", "How it moves against what it hangs from. Without one it is stiff.", {
        DataField::Enum("type", "Type", "", {
            { "stiff", "Stiff", "Moves with what it hangs from" },
            { "hinge", "Hinge", "Turns one way, as a knee does" },
            { "cone", "Cone", "Leans every way and twists, as a shoulder does" },
        }),
        DataField::Vector("axis", "Axis", "A hinge's pin, or the middle of a cone, in the bone's space.", 3, false),
        angleOrNone("min", "Least turn", "About the axis from the bind pose, at most zero."),
        angleOrNone("max", "Most turn", "About the axis from the bind pose, at least zero."),
        angleOrNone("swing", "Swing", "How far a cone's axis leans from the middle."),
        angle("swing_across", "Swing across", "How far it leans square to the way it leans that far. Without one the "
                                              "cone is round."),
        DataField::Vector("toward", "Leans toward", "The way it leans as far as its swing, and the opposite way, in the "
                                                    "bone's space.", 3, false),
    }, false);
}

DataFieldSchema PartsField()
{
    DataFieldSchema part = DataField::Record({}, "Part", {}, {
        Field("name", DataFieldKind::String, "Name", "What other parts and tools name it by."),
        Field("bone", DataFieldKind::String, "Bone", "The joint of the skeleton it moves with, by name."),
        Field("hangs_from", DataFieldKind::String, "Hangs from", "Another part. One part hangs from nothing.", false),
        RegionField("What a hit on it says it struck."),
        ShapesField(),
        JointField(),
    });
    DataFieldSchema parts = DataField::ArrayOf("parts", "Parts", "One for each piece of the body that moves on its own.",
                                               std::move(part), true);
    parts.Editor.Widget = "cards";
    parts.Editor.TitleKey = "name";
    parts.MergeKey = "name";
    parts.MaxElements = static_cast<std::uint32_t>(kMostAnatomyParts);
    return parts;
}

DataFieldSchema LimbsField()
{
    DataFieldSchema limb = DataField::Record({}, "Limb", {}, {
        Field("name", DataFieldKind::String, "Name", "What asks it to reach or look names it by."),
        DataField::Enum("does", "Does", "", {
            { "plants", "Plants", "Finds the ground under its tip, as a foot does" },
            { "reaches", "Reaches", "Brings its tip to a point, as a hand does" },
            { "looks", "Looks", "Turns its tip to face a point, as a head does" },
        }),
        Field("tip", DataFieldKind::String, "Tip", "The part that is put somewhere."),
        Field("from", DataFieldKind::String, "From", "The first part that turns to put it there. Without one a leg or an "
                                                     "arm bends at the two nearest joints, and a look turns the tip alone.",
              false),
        AnimPredicateSchema("when", "When", "Every row passes while it does so. Without any it always does."),
    });
    DataFieldSchema limbs = DataField::ArrayOf("limbs", "Limbs", "What the parts are put to besides what a clip does.",
                                               std::move(limb), false);
    limbs.Editor.Widget = "cards";
    limbs.Editor.TitleKey = "name";
    limbs.MergeKey = "name";
    limbs.MaxElements = static_cast<std::uint32_t>(kMostAnatomyLimbs);
    return limbs;
}

DataSchema MakeSchema()
{
    DataFieldSchema skeleton = Field("skeleton", DataFieldKind::AssetRef, "Skeleton", "Whose bones the parts name.");
    skeleton.Reference.AssetTypeFilter = AssetType::Skeleton;

    DataSchema schema;
    schema.TypeName = std::string(kAnatomyType);
    schema.DisplayName = "Anatomy";
    schema.Description = "What a character's body is made of: the parts a shot strikes and how they hang together.";
    schema.Root.Kind = DataFieldKind::Record;
    schema.Root.Children = {
        std::move(skeleton),
        Measured(DataField::OptionalNumber("mass", "Weight", "Of the whole character.", AnatomyData{}.Mass, 0.0), "kg"),
        PartsField(),
        LimbsField(),
    };
    return schema;
}

bool IsThreeNumbers(const JsonValue& value)
{
    return value.IsArray() && value.AsArray().size() == 3 && std::ranges::all_of(value.AsArray(), &JsonValue::IsNumber);
}

Vec3d Vec3Or(const JsonValue& data, std::string_view key, const Vec3d& fallback)
{
    const JsonValue* value = data.Find(key);
    return value != nullptr && IsThreeNumbers(*value) ? ReadVec3(*value) : fallback;
}

float NumberOr(const JsonValue& data, std::string_view key, float fallback)
{
    return static_cast<float>(data.NumberOr(key, fallback));
}

std::span<const JsonValue> ElementsOf(const JsonValue& data, std::string_view key)
{
    const JsonValue* value = data.Find(key);
    return value != nullptr && value->IsArray() ? std::span<const JsonValue>(value->AsArray())
                                                : std::span<const JsonValue>{};
}

CollisionShape ReadShape(const JsonValue& data)
{
    const std::string_view type = data.TextOr("type");
    CollisionShape shape;
    shape.Type = type == "sphere" ? CollisionShapeType::Sphere
               : type == "box"    ? CollisionShapeType::Box
                                  : CollisionShapeType::Capsule;
    shape.Radius = NumberOr(data, "radius", 0.0f);
    shape.HalfHeight = NumberOr(data, "half_height", 0.0f);
    shape.HalfExtents = Vec3Or(data, "half_extents", Vec3d::Zero());
    shape.Center = Vec3Or(data, "center", Vec3d::Zero());
    shape.Orientation = Quatf::FromPitchYawRollDegrees(Vec3Or(data, "rotation", Vec3d::Zero()));
    return shape;
}

// What of it is square to the axis; nothing where it runs along it.
Vec3d ReadToward(const JsonValue& data, const Vec3d& axis)
{
    constexpr float kLeastAside = 1.0e-3f;
    const Vec3d toward = UnitOr(Vec3Or(data, "toward", PlainTowardOf(axis)), Vec3d::Zero());
    const Vec3d aside = toward - axis * toward.Dot(axis);
    return aside.Magnitude() > kLeastAside ? aside.Normalized() : Vec3d::Zero();
}

AnatomyJoint ReadJoint(const JsonValue* data)
{
    if (data == nullptr || !data->IsObject())
        return {};
    const std::string_view type = data->TextOr("type");
    const Vec3d axis = UnitOr(Vec3Or(*data, "axis", Vec3d::Zero()), Vec3d::Zero());
    const float swing = NumberOr(*data, "swing", 0.0f);
    return AnatomyJoint{
        .Kind = type == "hinge" ? AnatomyJointKind::Hinge
              : type == "cone"  ? AnatomyJointKind::Cone
                                : AnatomyJointKind::Stiff,
        .Axis = axis,
        .MinTurn = ToRadians(NumberOr(*data, "min", 0.0f)),
        .MaxTurn = ToRadians(NumberOr(*data, "max", 0.0f)),
        .Swing = ToRadians(swing),
        .SwingAcross = ToRadians(NumberOr(*data, "swing_across", swing)),
        .Toward = ReadToward(*data, axis),
    };
}

AnatomyPart ReadPart(const JsonValue& data)
{
    AnatomyPart part{ .Name = std::string(data.TextOr("name")), .Bone = std::string(data.TextOr("bone")),
                      .Joint = ReadJoint(data.Find("joint")) };
    const std::string_view region = data.TextOr("region");
    for (const JsonValue& shape : ElementsOf(data, "shapes"))
        part.Shapes.push_back({ ReadShape(shape), std::string(shape.TextOr("region", region)) });
    return part;
}

AnatomyLimbUse LimbUseNamed(std::string_view word)
{
    return word == "plants"  ? AnatomyLimbUse::Plants
         : word == "reaches" ? AnatomyLimbUse::Reaches
         : word == "looks"   ? AnatomyLimbUse::Looks
                             : AnatomyLimbUse::None;
}

std::string FieldOfLimb(std::size_t limb)
{
    return std::format("$.data.limbs[{}]", limb);
}

// `error` says what is wrong with its condition, which is then as far as it could be read.
AnatomyLimb ReadLimb(const JsonValue& data, const std::string& at, std::string& error)
{
    AnatomyLimb limb{ .Name = std::string(data.TextOr("name")), .Does = LimbUseNamed(data.TextOr("does")),
                      .Tip = std::string(data.TextOr("tip")), .From = std::string(data.TextOr("from")) };
    (void)ReadAnimPredicate(data.Find("when"), at + ".when", limb.When, error);
    return limb;
}

AnatomyFault AnatomyFaultAt(AnatomyFaultKind kind, std::string field, std::string text)
{
    return { .Kind = kind, .Part = {}, .Text = std::move(text), .Field = std::move(field) };
}

std::optional<AnatomyFault> FaultOfJoint(const AnatomyJoint& joint)
{
    if (joint.Kind == AnatomyJointKind::Stiff)
        return std::nullopt;
    if (joint.Axis == Vec3d::Zero())
        return AnatomyFaultAt(AnatomyFaultKind::Joint, ".joint.axis", "names no axis for its joint to turn about");
    const bool hinge = joint.Kind == AnatomyJointKind::Hinge;
    if (!hinge && joint.Toward == Vec3d::Zero())
        return AnatomyFaultAt(AnatomyFaultKind::Joint, ".joint.toward", "has a cone that leans toward its own axis");
    const JointFrame frame{ .Axis = joint.Axis, .Normal = hinge ? PlainTowardOf(joint.Axis) : joint.Toward };
    const JointFault fault = hinge
                               ? FaultOf(HingeConstraintDesc{ .FrameInA = frame, .FrameInB = frame,
                                                              .MinAngle = joint.MinTurn, .MaxAngle = joint.MaxTurn })
                               : FaultOf(SwingTwistConstraintDesc{ .FrameInA = frame, .FrameInB = frame,
                                                                   .MaxSwing = joint.Swing,
                                                                   .MaxSwingAcross = joint.SwingAcross,
                                                                   .MinTwist = joint.MinTurn,
                                                                   .MaxTwist = joint.MaxTurn });
    if (fault == JointFault::None)
        return std::nullopt;
    std::string_view why = DescribeJointFault(fault);
    why.remove_suffix(why.ends_with('.') ? 1 : 0);
    return AnatomyFaultAt(AnatomyFaultKind::Joint, ".joint", std::format("has a joint that cannot be made. {}", why));
}

// The backend takes a box with no thickness, for floors, and a part of a body has to weigh something.
bool HasThickness(const CollisionShape& shape)
{
    const Vec3d& half = shape.HalfExtents;
    return shape.Type != CollisionShapeType::Box || std::min({ half.X, half.Y, half.Z }) > 0.0f;
}

std::optional<AnatomyFault> FaultOfShapes(const AnatomyPart& part)
{
    if (part.Shapes.empty())
        return AnatomyFaultAt(AnatomyFaultKind::Shape, ".shapes", "has no shape for a shot to strike");
    GameplayTagRegistry tagSyntax;
    for (std::size_t s = 0; s < part.Shapes.size(); ++s)
    {
        const AnatomyShape& shape = part.Shapes[s];
        const BodyPart made{ .Shape = shape.Shape };
        if (!HasThickness(shape.Shape) || FaultOf(std::span(&made, 1)) != BodyPartsFault::None)
            return AnatomyFaultAt(AnatomyFaultKind::Shape, std::format(".shapes[{}]", s), "has a shape with no size");
        GameplayTagError error;
        if (!shape.Region.empty() && !tagSyntax.RegisterTag(shape.Region, &error))
            return AnatomyFaultAt(AnatomyFaultKind::Region, std::format(".shapes[{}].region", s),
                      std::format("names a region that is no tag. {}", error.Message));
    }
    return std::nullopt;
}

const AnatomyPart* FindPart(const std::vector<AnatomyPart>& parts, std::string_view name)
{
    const auto found = std::ranges::find(parts, name, &AnatomyPart::Name);
    return found != parts.end() ? &*found : nullptr;
}

bool HangsFromItself(const std::vector<AnatomyPart>& parts, const AnatomyPart& part)
{
    const AnatomyPart* at = &part;
    for (std::size_t steps = 0; at->HangsFrom != kHangsFromNothing; ++steps)
    {
        if (steps == parts.size())
            return true;
        at = &parts[static_cast<std::size_t>(at->HangsFrom)];
    }
    return false;
}

// `root` is the first that hangs from nothing.
std::optional<AnatomyFault> FaultOfHanging(const std::vector<AnatomyPart>& parts, const AnatomyPart& part,
                                           const AnatomyPart* root)
{
    if (HangsFromItself(parts, part))
        return AnatomyFaultAt(AnatomyFaultKind::Ring, ".hangs_from", "hangs from itself, through the parts between");
    if (part.HangsFrom != kHangsFromNothing)
        return std::nullopt;
    if (&part != root)
        return AnatomyFaultAt(AnatomyFaultKind::Loose, ".hangs_from",
                  std::format("hangs from nothing, as '{}' does, and only one part may", root->Name));
    if (part.Joint.Kind != AnatomyJointKind::Stiff)
        return AnatomyFaultAt(AnatomyFaultKind::Joint, ".joint", "hangs from nothing, so it has no joint");
    return std::nullopt;
}

std::optional<AnatomyFault> FaultOfPart(const std::vector<AnatomyPart>& parts, const AnatomyPart& part,
                                        const AnatomyPart* root)
{
    if (part.Name.empty())
        return AnatomyFaultAt(AnatomyFaultKind::Name, ".name", "has no name");
    if (FindPart(parts, part.Name) != &part)
        return AnatomyFaultAt(AnatomyFaultKind::Name, ".name", "has the name of another part");
    if (part.Bone.empty())
        return AnatomyFaultAt(AnatomyFaultKind::Bone, ".bone", "names no bone");
    if (std::optional<AnatomyFault> fault = FaultOfShapes(part))
        return fault;
    if (std::optional<AnatomyFault> fault = FaultOfJoint(part.Joint))
        return fault;
    return FaultOfHanging(parts, part, root);
}

void AppendFaultsOfRoom(const std::vector<AnatomyPart>& parts, std::vector<AnatomyFault>& faults)
{
    std::size_t shapes = 0;
    for (const AnatomyPart& part : parts)
        shapes += part.Shapes.size();
    if (parts.size() > kMostAnatomyParts)
        faults.push_back(AnatomyFaultAt(AnatomyFaultKind::Room, "$.data.parts",
                                        std::format("It has {} parts, and a body has at most {}.", parts.size(),
                                                    kMostAnatomyParts)));
    if (shapes > kMostBodyParts)
        faults.push_back(AnatomyFaultAt(AnatomyFaultKind::Room, "$.data.parts",
                                        std::format("It has {} shapes, and a body has at most {}.", shapes, kMostBodyParts)));
}

std::string_view UseWordOf(const AnatomyLimb& limb)
{
    return limb.Does == AnatomyLimbUse::Plants ? "plants" : "reaches";
}

// `mover` has, for each part, the limb before this one that moves it.
std::string WhyTooFewOrManyBends(const AnatomyLimb& limb, std::size_t bends)
{
    if (limb.Does == AnatomyLimbUse::Looks)
        return bends == 0 ? "looks, and no part of it has a joint that turns" : "";
    if (bends == 2)
        return "";
    return std::format("{} and bends {} above its tip, and only one that bends twice can", UseWordOf(limb),
                       bends == 0 ? "nowhere" : bends == 1 ? "once" : std::format("{} times", bends));
}

std::optional<AnatomyFault> FaultOfLimb(const AnatomyData& body, std::size_t at,
                                        const std::vector<const AnatomyLimb*>& mover)
{
    const AnatomyLimb& limb = body.Limbs[at];
    const auto fault = [&](std::string_view field, std::string text) {
        return AnatomyFaultAt(AnatomyFaultKind::Limb, FieldOfLimb(at) + std::string(field),
                              std::format("The limb '{}' {}.", limb.Name, text));
    };
    if (limb.Name.empty())
        return AnatomyFaultAt(AnatomyFaultKind::Limb, FieldOfLimb(at) + ".name", "A limb has no name.");
    if (std::ranges::find(body.Limbs, limb.Name, &AnatomyLimb::Name) != body.Limbs.begin() + static_cast<std::ptrdiff_t>(at))
        return fault(".name", "has the name of another limb");
    if (limb.Does == AnatomyLimbUse::None)
        return fault(".does", "does nothing that a limb does");
    if (FindPart(body.Parts, limb.Tip) == nullptr)
        return fault(".tip", std::format("has '{}' for its tip, which is not a part", limb.Tip));
    if (!limb.From.empty() && FindPart(body.Parts, limb.From) == nullptr)
        return fault(".from", std::format("turns from '{}', which is not a part", limb.From));
    const std::vector<std::uint16_t> parts = PartsOfLimb(body, limb);
    if (parts.empty())
        return fault(".from", std::format("turns from '{}', and its tip '{}' does not hang from that", limb.From, limb.Tip));
    if (const std::string wrong = WhyTooFewOrManyBends(limb, BendsOfLimb(body, limb, parts).size()); !wrong.empty())
        return fault(".from", wrong);
    if (const AnatomyPart& first = body.Parts[parts.front()]; first.HangsFrom == kHangsFromNothing)
        return fault(".from", std::format("starts at '{}', which hangs from nothing, so it has nothing to turn against",
                                          first.Name));
    for (const std::uint16_t part : parts)
        if (mover[part] != nullptr)
            return fault(".from", std::format("moves '{}', as the limb '{}' does already", body.Parts[part].Name,
                                              mover[part]->Name));
    return std::nullopt;
}

void AppendFaultsOfLimbs(const AnatomyData& body, std::vector<AnatomyFault>& faults)
{
    if (body.Limbs.size() > kMostAnatomyLimbs)
        faults.push_back(AnatomyFaultAt(AnatomyFaultKind::Room, "$.data.limbs",
                                        std::format("It has {} limbs, and a body has at most {}.", body.Limbs.size(),
                                                    kMostAnatomyLimbs)));
    std::vector<const AnatomyLimb*> mover(body.Parts.size());
    for (std::size_t limb = 0; limb < body.Limbs.size(); ++limb)
        if (std::optional<AnatomyFault> fault = FaultOfLimb(body, limb, mover))
            faults.push_back(*std::move(fault));
        else
            for (const std::uint16_t part : PartsOfLimb(body, body.Limbs[limb]))
                mover[part] = &body.Limbs[limb];
}

// Read, such a limb always does what it does.
std::string FaultOfConditions(std::span<const JsonValue> limbs)
{
    std::string error;
    for (std::size_t limb = 0; limb < limbs.size() && error.empty(); ++limb)
        (void)ReadLimb(limbs[limb], FieldOfLimb(limb), error);
    return error;
}

// Read, such a part hangs from nothing: only the file still says from what.
std::string FaultOfHolderNames(const std::vector<AnatomyPart>& parts, std::span<const JsonValue> written)
{
    for (std::size_t p = 0; p < parts.size(); ++p)
        if (const std::string_view named = written[p].TextOr("hangs_from");
            !named.empty() && FindPart(parts, named) == nullptr)
            return std::format("$.data.parts[{}].hangs_from '{}' hangs from '{}', which is not a part.", p, parts[p].Name,
                               named);
    return {};
}

std::string AsRefusal(const AnatomyData& anatomy, const AnatomyFault& fault)
{
    return fault.Part ? std::format("{} '{}' {}.", fault.Field, anatomy.Parts[*fault.Part].Name, fault.Text)
                      : std::format("{} {}", fault.Field, fault.Text);
}

DataAssetCompileResult Compile(const JsonValue& data)
{
    auto anatomy = std::make_shared<AnatomyData>(ReadAnatomy(data));
    if (std::string fault = FaultOfHolderNames(anatomy->Parts, ElementsOf(data, "parts")); !fault.empty())
        return { {}, {}, std::move(fault) };
    if (std::string fault = FaultOfConditions(ElementsOf(data, "limbs")); !fault.empty())
        return { {}, {}, std::move(fault) };
    if (const std::vector<AnatomyFault> faults = FaultsOf(*anatomy); !faults.empty())
        return { {}, {}, AsRefusal(*anatomy, faults.front()) };
    std::vector<AssetRef> dependencies{ { AssetType::Skeleton, anatomy->SkeletonPath } };
    return { std::move(anatomy), std::move(dependencies), {} };
}
} // namespace

bool HangsUnder(const AnatomyData& body, std::size_t part, std::size_t above)
{
    for (std::size_t steps = 0; steps <= body.Parts.size(); ++steps)
    {
        if (part == above)
            return true;
        if (body.Parts[part].HangsFrom == kHangsFromNothing)
            return false;
        part = static_cast<std::size_t>(body.Parts[part].HangsFrom);
    }
    return false;
}

std::vector<std::uint16_t> PartsOfLimb(const AnatomyData& anatomy, const AnatomyLimb& limb)
{
    std::vector<std::uint16_t> parts;
    const AnatomyPart* at = FindPart(anatomy.Parts, limb.Tip);
    std::size_t bends = 0;
    while (at != nullptr && parts.size() < anatomy.Parts.size())
    {
        parts.push_back(static_cast<std::uint16_t>(at - anatomy.Parts.data()));
        bends += parts.size() > 1 && at->Joint.Kind != AnatomyJointKind::Stiff ? 1 : 0;
        const bool enough = limb.Does == AnatomyLimbUse::Looks || bends == 2;
        const bool last = at->HangsFrom == kHangsFromNothing;
        if (limb.From.empty() ? enough || last : at->Name == limb.From)
        {
            std::ranges::reverse(parts);
            return parts;
        }
        at = last ? nullptr : &anatomy.Parts[static_cast<std::size_t>(at->HangsFrom)];
    }
    return {};
}

std::vector<std::uint16_t> BendsOfLimb(const AnatomyData& anatomy, const AnatomyLimb& limb,
                                       std::span<const std::uint16_t> parts)
{
    std::vector<std::uint16_t> bends;
    const std::size_t turned = limb.Does == AnatomyLimbUse::Looks || parts.empty() ? parts.size() : parts.size() - 1;
    std::ranges::copy_if(parts.first(turned), std::back_inserter(bends), [&](std::uint16_t part) {
        return anatomy.Parts[part].Joint.Kind != AnatomyJointKind::Stiff;
    });
    return bends;
}

AnatomyData ReadAnatomy(const JsonValue& data)
{
    AnatomyData anatomy;
    anatomy.SkeletonPath = data.TextOr("skeleton");
    anatomy.Mass = NumberOr(data, "mass", anatomy.Mass);
    const std::span<const JsonValue> written = ElementsOf(data, "parts");
    for (const JsonValue& part : written)
        anatomy.Parts.push_back(ReadPart(part));
    for (std::size_t p = 0; p < written.size(); ++p)
        if (const std::string_view named = written[p].TextOr("hangs_from"); !named.empty())
            if (const AnatomyPart* held = FindPart(anatomy.Parts, named))
                anatomy.Parts[p].HangsFrom = static_cast<std::int16_t>(held - anatomy.Parts.data());
    std::string unread;
    for (const JsonValue& limb : ElementsOf(data, "limbs"))
        anatomy.Limbs.push_back(ReadLimb(limb, FieldOfLimb(anatomy.Limbs.size()), unread));
    return anatomy;
}

std::vector<AnatomyFault> FaultsOf(const AnatomyData& anatomy)
{
    std::vector<AnatomyFault> faults;
    if (anatomy.SkeletonPath.empty())
        faults.push_back(AnatomyFaultAt(AnatomyFaultKind::Skeleton, "$.data.skeleton",
                                        "The parts name bones, so the anatomy names the skeleton they belong to."));
    if (!(anatomy.Mass > 0.0f))
        faults.push_back(AnatomyFaultAt(AnatomyFaultKind::Weight, "$.data.mass", "The character's weight is above zero."));
    if (anatomy.Parts.empty())
        faults.push_back(AnatomyFaultAt(AnatomyFaultKind::NoParts, "$.data.parts", "An anatomy has at least one part."));
    AppendFaultsOfRoom(anatomy.Parts, faults);
    const auto root = std::ranges::find(anatomy.Parts, kHangsFromNothing, &AnatomyPart::HangsFrom);
    for (std::size_t p = 0; p < anatomy.Parts.size(); ++p)
        if (std::optional<AnatomyFault> fault =
                FaultOfPart(anatomy.Parts, anatomy.Parts[p], root != anatomy.Parts.end() ? &*root : nullptr))
        {
            fault->Part = p;
            fault->Field = std::format("$.data.parts[{}]{}", p, fault->Field);
            faults.push_back(*std::move(fault));
        }
    AppendFaultsOfLimbs(anatomy, faults);
    return faults;
}

void RegisterAnatomyData(DataAssetTypeRegistry& types, DataSchemaRegistry& schemas)
{
    if (!types.Register({ std::string(kAnatomyType), 1, Compile }))
        return;
    if (!schemas.Register(MakeSchema()))
        (void)types.Unregister(kAnatomyType);
}

void UnregisterAnatomyData(DataAssetTypeRegistry& types, DataSchemaRegistry& schemas)
{
    if (types.Unregister(kAnatomyType))
        (void)schemas.Unregister(kAnatomyType);
}
