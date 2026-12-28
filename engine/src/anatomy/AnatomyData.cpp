#include <anatomy/AnatomyData.h>

#include <anim/AnimRigData.h>
#include <core/metadata/DataSchemaFields.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <math/Angle.h>
#include <math/VecJson.h>
#include <math/geometry/3d/OrthonormalBasis.h>
#include <math/geometry/3d/UnitOr.h>
#include <physics/JointFaults.h>

#include <algorithm>
#include <format>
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
    if (const std::vector<AnatomyFault> faults = FaultsOf(*anatomy); !faults.empty())
        return { {}, {}, AsRefusal(*anatomy, faults.front()) };
    std::vector<AssetRef> dependencies{ { AssetType::Skeleton, anatomy->SkeletonPath } };
    return { std::move(anatomy), std::move(dependencies), {} };
}
} // namespace

Vec3d PlainTowardOf(const Vec3d& axis)
{
    return OrthonormalBasisOf(axis).first;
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
