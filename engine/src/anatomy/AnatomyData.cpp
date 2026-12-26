#include <anatomy/AnatomyData.h>

#include <anim/AnimRigData.h>
#include <core/metadata/DataSchemaFields.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <math/Angle.h>
#include <math/VecJson.h>
#include <math/geometry/3d/OrthonormalBasis.h>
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
        DataFieldSchema field = Measured(Field(std::move(key), DataFieldKind::Float, std::move(label),
                                               std::move(summary), false), "deg");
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
        angle("min", "Least turn", "About the axis from the bind pose, at most zero."),
        angle("max", "Most turn", "About the axis from the bind pose, at least zero."),
        angle("swing", "Swing", "How far a cone's axis leans from the middle."),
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

AnatomyJoint ReadJoint(const JsonValue* data)
{
    if (data == nullptr || !data->IsObject())
        return {};
    const std::string_view type = data->TextOr("type");
    const Vec3d axis = Vec3Or(*data, "axis", Vec3d::Zero());
    return AnatomyJoint{
        .Kind = type == "hinge" ? AnatomyJointKind::Hinge
              : type == "cone"  ? AnatomyJointKind::Cone
                                : AnatomyJointKind::Stiff,
        .Axis = axis == Vec3d::Zero() ? axis : axis.Normalized(),
        .MinTurn = ToRadians(NumberOr(*data, "min", 0.0f)),
        .MaxTurn = ToRadians(NumberOr(*data, "max", 0.0f)),
        .Swing = ToRadians(NumberOr(*data, "swing", 0.0f)),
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

// Empty when there is nothing wrong with it.
std::string FaultOfJoint(const AnatomyPart& part)
{
    const AnatomyJoint& joint = part.Joint;
    if (joint.Kind == AnatomyJointKind::Stiff)
        return {};
    if (joint.Axis == Vec3d::Zero())
        return std::format(".joint.axis '{}' names no axis for its joint to turn about.", part.Name);
    const JointFrame frame{ .Axis = joint.Axis, .Normal = OrthonormalBasisOf(joint.Axis).first };
    JointFault fault = JointFault::None;
    if (joint.Kind == AnatomyJointKind::Hinge)
        fault = FaultOf(HingeConstraintDesc{ .FrameInA = frame, .FrameInB = frame, .MinAngle = joint.MinTurn,
                                             .MaxAngle = joint.MaxTurn });
    else
        fault = FaultOf(SwingTwistConstraintDesc{ .FrameInA = frame, .FrameInB = frame, .MaxSwing = joint.Swing,
                                                  .MinTwist = joint.MinTurn, .MaxTwist = joint.MaxTurn });
    if (fault == JointFault::None)
        return {};
    return std::format(".joint '{}': {}", part.Name, DescribeJointFault(fault));
}

// The backend takes a box with no thickness, for floors, and a part of a body has to weigh something.
bool HasThickness(const CollisionShape& shape)
{
    const Vec3d& half = shape.HalfExtents;
    return shape.Type != CollisionShapeType::Box || std::min({ half.X, half.Y, half.Z }) > 0.0f;
}

std::string FaultOfShapes(const AnatomyPart& part)
{
    GameplayTagRegistry tagSyntax;
    if (part.Shapes.empty())
        return std::format(".shapes '{}' has no shape for a shot to strike.", part.Name);
    for (std::size_t s = 0; s < part.Shapes.size(); ++s)
    {
        const AnatomyShape& shape = part.Shapes[s];
        const BodyPart made{ .Shape = shape.Shape };
        if (!HasThickness(shape.Shape) || FaultOf(std::span(&made, 1)) != BodyPartsFault::None)
            return std::format(".shapes[{}] '{}' has a shape with no size.", s, part.Name);
        GameplayTagError error;
        if (!shape.Region.empty() && !tagSyntax.RegisterTag(shape.Region, &error))
            return std::format(".shapes[{}].region '{}': {}", s, part.Name, error.Message);
    }
    return {};
}

std::string FaultOfPart(const AnatomyPart& part)
{
    if (part.Name.empty())
        return ".name A part has a name.";
    if (part.Bone.empty())
        return std::format(".bone '{}' names no bone.", part.Name);
    if (std::string fault = FaultOfShapes(part); !fault.empty())
        return fault;
    return FaultOfJoint(part);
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

// After every part hangs from what it names.
std::string FaultOfHanging(const std::vector<AnatomyPart>& parts)
{
    const AnatomyPart* root = nullptr;
    for (std::size_t p = 0; p < parts.size(); ++p)
    {
        const AnatomyPart& part = parts[p];
        const std::string at = std::format("$.data.parts[{}]", p);
        if (HangsFromItself(parts, part))
            return std::format("{}.hangs_from '{}' hangs from itself, through the parts between.", at, part.Name);
        if (part.HangsFrom != kHangsFromNothing)
            continue;
        if (root != nullptr)
            return std::format("{}.hangs_from '{}' and '{}' both hang from nothing, and only one part may.", at,
                               root->Name, part.Name);
        if (part.Joint.Kind != AnatomyJointKind::Stiff)
            return std::format("{}.joint '{}' hangs from nothing, so it has no joint.", at, part.Name);
        root = &part;
    }
    return {};
}

std::string FaultOfParts(const std::vector<AnatomyPart>& parts, std::span<const JsonValue> written)
{
    if (parts.empty())
        return "$.data.parts An anatomy has at least one part.";
    std::size_t shapes = 0;
    for (std::size_t p = 0; p < parts.size(); ++p)
    {
        const AnatomyPart& part = parts[p];
        std::string fault = FaultOfPart(part);
        if (fault.empty() && FindPart(parts, part.Name) != &part)
            fault = std::format(".name Two parts are named '{}'.", part.Name);
        shapes += part.Shapes.size();
        if (fault.empty() && shapes > kMostBodyParts)
            fault = std::format(".shapes With '{}' there are more than {} shapes, the most a body has.", part.Name,
                                kMostBodyParts);
        if (!fault.empty())
            return std::format("$.data.parts[{}]{}", p, fault);
    }
    for (std::size_t p = 0; p < parts.size(); ++p)
        if (const std::string_view named = written[p].TextOr("hangs_from");
            !named.empty() && FindPart(parts, named) == nullptr)
            return std::format("$.data.parts[{}].hangs_from '{}' hangs from '{}', which is not a part.", p, parts[p].Name,
                               named);
    return FaultOfHanging(parts);
}

DataAssetCompileResult Compile(const JsonValue& data)
{
    auto anatomy = std::make_shared<AnatomyData>(ReadAnatomy(data));
    if (anatomy->SkeletonPath.empty())
        return { {}, {}, "$.data.skeleton The parts name bones, so the anatomy names the skeleton they belong to." };
    if (!(anatomy->Mass > 0.0f))
        return { {}, {}, "$.data.mass The character's weight is above zero." };
    if (std::string fault = FaultOfParts(anatomy->Parts, ElementsOf(data, "parts")); !fault.empty())
        return { {}, {}, std::move(fault) };
    std::vector<AssetRef> dependencies{ { AssetType::Skeleton, anatomy->SkeletonPath } };
    return { std::move(anatomy), std::move(dependencies), {} };
}
} // namespace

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
