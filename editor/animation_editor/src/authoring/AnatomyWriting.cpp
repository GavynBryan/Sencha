#include "authoring/AnatomyWriting.h"

#include "authoring/AnatomyChanges.h"
#include "authoring/AnatomyCones.h"
#include "data/DataDocument.h"
#include "data/DataPatch.h"
#include "data/DataPath.h"
#include "json/JsonObjectEdit.h"

#include <anatomy/AnatomyData.h>
#include <core/metadata/DataSchema.h>
#include <math/Angle.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <optional>
#include <string>
#include <utility>

namespace
{
constexpr std::string_view kParts = "$.data.parts";

std::string PathOf(std::string_view part, std::string_view member = {})
{
    return member.empty() ? std::format("{}{{{}}}", kParts, part) : std::format("{}{{{}}}.{}", kParts, part, member);
}

std::string PathOfLimb(std::string_view limb, std::string_view member)
{
    return std::format("$.data.limbs{{{}}}.{}", limb, member);
}

// Rounded as a double, so it is written as short as it reads.
double Rounded(float value, double steps)
{
    const double rounded = std::round(static_cast<double>(value) * steps) / steps;
    return rounded == 0.0 ? 0.0 : rounded;
}

JsonValue Metres(float value)
{
    return Rounded(value, 1000.0);
}

JsonValue Degrees(float radians)
{
    return Rounded(ToDegrees(radians), 10.0);
}

JsonValue Triple(const Vec3d& value, double steps)
{
    return JsonValue::Array{ Rounded(value.X, steps), Rounded(value.Y, steps), Rounded(value.Z, steps) };
}

JsonValue Turn(const Quatf& turn)
{
    const Vec3d angles = turn.ToPitchYawRoll();
    return Triple({ ToDegrees(angles.X), ToDegrees(angles.Y), ToDegrees(angles.Z) }, 10.0);
}

std::string_view TypeName(CollisionShapeType type)
{
    switch (type)
    {
    case CollisionShapeType::Sphere:  return "sphere";
    case CollisionShapeType::Box:     return "box";
    case CollisionShapeType::Capsule: return "capsule";
    }
    return "capsule";
}

std::string_view TypeName(AnatomyJointKind kind)
{
    switch (kind)
    {
    case AnatomyJointKind::Stiff: return "stiff";
    case AnatomyJointKind::Hinge: return "hinge";
    case AnatomyJointKind::Cone:  return "cone";
    }
    return "stiff";
}

void WriteShape(JsonValue& held, const CollisionShape& shape)
{
    SetMember(held, "type", std::string(TypeName(shape.Type)));
    const bool box = shape.Type == CollisionShapeType::Box;
    if (box)
        SetMember(held, "half_extents", Triple(shape.HalfExtents, 1000.0));
    else
        SetMember(held, "radius", Metres(shape.Radius));
    if (shape.Type == CollisionShapeType::Capsule)
        SetMember(held, "half_height", Metres(shape.HalfHeight));
    else
        EraseMember(held, "half_height");
    EraseMember(held, box ? "radius" : "half_extents");
    SetMember(held, "center", Triple(shape.Center, 1000.0));
    if (shape.Type != CollisionShapeType::Sphere)
        SetMember(held, "rotation", Turn(shape.Orientation));
}

void WriteRegion(JsonValue& held, const std::string& region)
{
    if (region.empty())
        EraseMember(held, "region");
    else
        SetMember(held, "region", region);
}

// `whole` states what a joint does without as well, for one written over an inherited joint.
JsonValue JointOf(const AnatomyJoint& joint, bool whole)
{
    JsonValue written(JsonValue::Object{});
    SetMember(written, "type", std::string(TypeName(joint.Kind)));
    if (joint.Kind == AnatomyJointKind::Stiff)
        return written;
    SetMember(written, "axis", Triple(joint.Axis, 1000.0));
    if (joint.Kind == AnatomyJointKind::Cone)
        SetMember(written, "swing", Degrees(joint.Swing));
    if (joint.Kind == AnatomyJointKind::Cone && (whole || !IsRound(joint)))
    {
        SetMember(written, "swing_across", Degrees(joint.SwingAcross));
        SetMember(written, "toward", Triple(joint.Toward, 1000.0));
    }
    SetMember(written, "min", Degrees(joint.MinTurn));
    SetMember(written, "max", Degrees(joint.MaxTurn));
    return written;
}

// What a part says for all its shapes: nothing where one of them counts as nothing, which a shape cannot say itself.
std::string RegionForAll(const AnatomyPart& part, std::string_view said)
{
    const auto counts = [&](std::string_view region) {
        return std::ranges::find(part.Shapes, region, &AnatomyShape::Region) != part.Shapes.end();
    };
    if (part.Shapes.empty() || counts({}))
        return {};
    return counts(said) ? std::string(said) : part.Shapes.front().Region;
}

// `region` is the part's own, which its shapes need not repeat.
JsonValue ShapesOf(const AnatomyPart& part, std::string_view region)
{
    JsonValue::Array shapes;
    for (const AnatomyShape& shape : part.Shapes)
    {
        JsonValue written(JsonValue::Object{});
        WriteShape(written, shape.Shape);
        if (shape.Region != region)
            SetMember(written, "region", shape.Region);
        shapes.push_back(std::move(written));
    }
    return shapes;
}

std::string_view NameOfHeld(const AnatomyData& body, const AnatomyPart& part)
{
    return part.HangsFrom == kHangsFromNothing ? std::string_view{}
                                               : body.Parts[static_cast<std::size_t>(part.HangsFrom)].Name;
}

// `whole` states what a part does without as well, for one written over an inherited part of the same name.
JsonValue PartOf(const AnatomyData& body, const AnatomyPart& part, bool whole)
{
    JsonValue written(JsonValue::Object{});
    SetMember(written, "name", part.Name);
    SetMember(written, "bone", part.Bone);
    if (const std::string_view held = NameOfHeld(body, part); whole || !held.empty())
        SetMember(written, "hangs_from", std::string(held));
    const std::string region = RegionForAll(part, {});
    if (!region.empty())
        SetMember(written, "region", region);
    SetMember(written, "shapes", ShapesOf(part, region));
    if (whole || part.Joint.Kind != AnatomyJointKind::Stiff)
        SetMember(written, "joint", JointOf(part.Joint, whole));
    return written;
}

bool Same(const std::vector<AnatomyShape>& a, const std::vector<AnatomyShape>& b)
{
    return std::ranges::equal(a, b, [](const AnatomyShape& one, const AnatomyShape& other) {
        return one.Shape == other.Shape && one.Region == other.Region;
    });
}
} // namespace

AnatomyWriting::AnatomyWriting(const DataDocument& document, const DataSchema& schema)
    : Document(document)
    , Schema(schema)
    , Root(document.CopyRoot())
{
    if (Root.Find("data") == nullptr)
        SetMember(Root, "data", JsonValue::Object{});
}

JsonValue* AnatomyWriting::Locate(std::string_view path)
{
    const JsonValue* composed = Document.Composes() ? &Document.ComposedData() : nullptr;
    return LocateInPatch(*Root.Find("data"), composed, Schema.Root, path, true).Value;
}

void AnatomyWriting::Set(std::string_view path, JsonValue value)
{
    if (JsonValue* held = Locate(path))
        *held = std::move(value);
}

void AnatomyWriting::Remove(std::string_view path)
{
    (void)RemoveFromPatch(*Root.Find("data"), Document.Composes() ? &Document.ComposedData() : nullptr,
                          Document.InheritedData(), Schema.Root, path);
}

void AnatomyWriting::Change(const AnatomyData& before, const AnatomyData& after)
{
    for (const AnatomyPart& part : before.Parts)
        if (!PartNamed(after, part.Name))
            Remove(PathOf(part.Name));
    for (const AnatomyPart& part : after.Parts)
        if (const std::optional<std::size_t> was = PartNamed(before, part.Name))
            ChangePart(before, before.Parts[*was], after, part);
        else
            AddPart(after, part);
}

void AnatomyWriting::AddPart(const AnatomyData& after, const AnatomyPart& part)
{
    JsonValue* parts = Locate(kParts);
    if (parts == nullptr)
        return;
    if (parts->IsArray())
        parts->AsArray().push_back(PartOf(after, part, false));
    else
    {
        SetMember(*parts, part.Name, PartOf(after, part, true));
        if (RegionForAll(part, {}).empty())
            SetRegion(part.Name, {});
    }
}

void AnatomyWriting::ChangePart(const AnatomyData& before, const AnatomyPart& old, const AnatomyData& after,
                                const AnatomyPart& part)
{
    if (old.Bone != part.Bone)
        Set(PathOf(part.Name, "bone"), part.Bone);
    if (NameOfHeld(before, old) != NameOfHeld(after, part))
        Set(PathOf(part.Name, "hangs_from"), std::string(NameOfHeld(after, part)));
    if (old.Joint != part.Joint)
        Set(PathOf(part.Name, "joint"), JointOf(part.Joint, Document.Composes()));
    if (!Same(old.Shapes, part.Shapes))
        ChangeShapes(old, part);
}

// One changed shape of several leaves what is written of the others, and beside its own numbers.
void AnatomyWriting::ChangeShapes(const AnatomyPart& old, const AnatomyPart& part)
{
    const std::string path = PathOf(part.Name, "shapes");
    const JsonValue* written = FindDataValue(Document.ComposedData(), Schema.Root, PathOf(part.Name));
    const std::string said(written != nullptr ? written->TextOr("region") : std::string_view{});
    const std::string all = RegionForAll(part, said);
    if (all != said)
        SetRegion(part.Name, all);
    const JsonValue* were = written != nullptr ? written->Find("shapes") : nullptr;
    if (were == nullptr || !were->IsArray() || were->Size() != part.Shapes.size())
    {
        Set(path, ShapesOf(part, all));
        return;
    }
    for (std::size_t shape = 0; shape < part.Shapes.size(); ++shape)
    {
        const AnatomyShape& now = part.Shapes[shape];
        const std::string region = now.Region == all ? std::string{} : now.Region;
        const bool reshaped = old.Shapes[shape].Shape != now.Shape;
        if (!reshaped && were->AsArray()[shape].TextOr("region") == region)
            continue;
        if (JsonValue* held = Locate(path))
        {
            JsonValue& changed = held->AsArray()[shape];
            if (reshaped)
                WriteShape(changed, now.Shape);
            WriteRegion(changed, region);
        }
    }
}

void AnatomyWriting::SetRegion(std::string_view part, std::string_view region)
{
    if (region.empty())
        Remove(PathOf(part, "region"));
    else
        Set(PathOf(part, "region"), std::string(region));
}

bool AnatomyWriting::Rename(std::string_view part, std::string_view name)
{
    const AnatomyData body = ReadAnatomy(Document.ComposedData());
    if (PartNamed(body, name))
        return false;
    if (!RenameKeyedElement(*Root.Find("data"), Document.InheritedData(), Schema.Root, PathOf(part), name))
        return false;
    for (const AnatomyPart& other : body.Parts)
        if (NameOfHeld(body, other) == part)
            Set(PathOf(other.Name == part ? name : std::string_view(other.Name), "hangs_from"), std::string(name));
    for (const AnatomyLimb& limb : body.Limbs)
        for (const auto& [field, named] : { std::pair("tip", &limb.Tip), std::pair("from", &limb.From) })
            if (*named == part)
                Set(PathOfLimb(limb.Name, field), std::string(name));
    return true;
}

void AnatomyWriting::SetMass(float kilograms)
{
    Set("$.data.mass", Rounded(kilograms, 10.0));
}

JsonValue NewAnatomyDocument(const AnatomyData& body)
{
    JsonValue::Array parts;
    for (const AnatomyPart& part : body.Parts)
        parts.push_back(PartOf(body, part, false));
    JsonValue data(JsonValue::Object{});
    SetMember(data, "skeleton", body.SkeletonPath);
    SetMember(data, "mass", Rounded(body.Mass, 10.0));
    SetMember(data, "parts", std::move(parts));
    return data;
}
