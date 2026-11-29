#include "authoring/ParticleSubtypeAuthoring.h"

#include "authoring/ParticleEmitterEdits.h"
#include "data/DataDocument.h"
#include "data/DataPath.h"
#include "data/DataSubtypeAuthoring.h"
#include "data/JsonObjectEdit.h"

#include <particles/ParticleEffect.h>

#include <algorithm>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace
{
// A setting of a record (an emitter, or the effect) that applies only while
// `Applies` holds; it still shows when it holds something other than its
// default, so the compiler's refusal of it has a row to stand beside.
struct ContextualField
{
    std::string_view Member;
    std::string_view Label;
    bool (*Applies)(const JsonValue& record);
    bool (*AtDefault)(const JsonValue* value);
};

std::string ShapeOf(const JsonValue& emitter)
{
    const std::string shape = ReadMemberString(emitter, "shape");
    return shape.empty() ? std::string("point") : shape;
}

double NumberOr(const JsonValue* value, double fallback)
{
    return value != nullptr && value->IsNumber() ? value->AsNumber() : fallback;
}

bool Collides(const JsonValue& emitter)
{
    const JsonValue* collides = FindMember(emitter, "collides");
    return collides != nullptr && collides->IsBool() && collides->AsBool();
}

bool Bounces(const JsonValue& emitter)
{
    const std::string response = ReadMemberString(emitter, "on_contact");
    return Collides(emitter) && (response.empty() || response == "bounce");
}

bool NamesAContactEffect(const JsonValue& emitter)
{
    return Collides(emitter) && !ReadMemberString(emitter, "contact_effect").empty();
}

std::string FacingOf(const JsonValue& emitter)
{
    const std::string facing = ReadMemberString(emitter, "facing");
    return facing.empty() ? std::string("camera") : facing;
}

std::string RenderOf(const JsonValue& emitter)
{
    const std::string render = ReadMemberString(emitter, "render");
    return render.empty() ? std::string("billboard") : render;
}

bool IsBillboard(const JsonValue& emitter)
{
    return RenderOf(emitter) == "billboard";
}

bool IsMesh(const JsonValue& emitter)
{
    return RenderOf(emitter) == "mesh";
}

// A billboard's quad facing the camera or lying flat, and a mesh, turn; a
// ribbon and a quad standing up or along its velocity do not.
bool Turns(const JsonValue& emitter)
{
    if (!IsBillboard(emitter))
        return IsMesh(emitter);
    const std::string facing = FacingOf(emitter);
    return facing == "camera" || facing == "flat";
}

bool Stretches(const JsonValue& emitter)
{
    return IsBillboard(emitter) && FacingOf(emitter) == "velocity";
}

bool IsAbsentOrStill(const JsonValue* value)
{
    if (value == nullptr)
        return true;
    if (!value->IsArray())
        return false;
    return std::ranges::all_of(value->AsArray(), [](const JsonValue& end) { return end.IsNumber() && end.AsNumber() == 0.0; });
}

bool IsAbsentOrFalse(const JsonValue* value)
{
    return value == nullptr || (value->IsBool() && !value->AsBool());
}

bool IsAbsentOrEmpty(const JsonValue* value)
{
    return value == nullptr || (value->IsString() && value->AsString().empty());
}

bool IsAbsent(const JsonValue* value)
{
    return value == nullptr;
}

bool IsAbsentOrSolid(const JsonValue* value)
{
    if (value == nullptr)
        return true;
    if (!value->IsArray())
        return false;
    return std::ranges::all_of(value->AsArray(), [](const JsonValue& key) {
        const JsonValue* opacity = FindMember(key, "value");
        return opacity != nullptr && opacity->IsNumber() && opacity->AsNumber() == 1.0;
    });
}

template <const char* Default>
bool IsNameOrAbsent(const JsonValue* value)
{
    return value == nullptr || (value->IsString() && value->AsString() == Default);
}

constexpr char kCamera[] = "camera";
constexpr char kTumble[] = "tumble";

template <double Default>
bool IsNumberAt(const JsonValue* value)
{
    return NumberOr(value, Default) == Default;
}

const ContextualField kEmitterContextual[] = {
    { "radius", "Radius", [](const JsonValue& emitter) { return ShapeOf(emitter) == "sphere"; }, IsNumberAt<0.0> },
    { "angle", "Angle", [](const JsonValue& emitter) { return ShapeOf(emitter) == "cone"; }, IsNumberAt<180.0> },
    { "sort", "Sort particles",
      [](const JsonValue& emitter) {
          return IsBillboard(emitter) && NumberOr(FindMember(emitter, "additive"), 0.0) < 1.0;
      },
      IsAbsentOrFalse },
    { "mesh", "Mesh", IsMesh, IsAbsentOrEmpty },
    { "orient", "Orient", IsMesh, IsNameOrAbsent<kTumble> },
    { "facing", "Facing", IsBillboard, IsNameOrAbsent<kCamera> },
    { "flipbook", "Flipbook", IsBillboard, IsAbsent },
    { "additive", "Additive", [](const JsonValue& emitter) { return !IsMesh(emitter); }, IsNumberAt<0.0> },
    { "opacity_over_life", "Opacity over life", [](const JsonValue& emitter) { return !IsMesh(emitter); },
      IsAbsentOrSolid },
    { "turbulence_frequency", "Turbulence frequency",
      [](const JsonValue& emitter) { return NumberOr(FindMember(emitter, "turbulence"), 0.0) > 0.0; },
      IsNumberAt<1.0> },
    { "on_contact", "On contact", Collides,
      [](const JsonValue* value) { return value == nullptr || (value->IsString() && value->AsString() == "bounce"); } },
    { "restitution", "Bounciness", Bounces, IsNumberAt<0.5> },
    { "friction", "Friction", Bounces, IsNumberAt<0.2> },
    { "bounces_per_step", "Bounces per frame", Bounces, IsNumberAt<2.0> },
    { "hits_characters", "Hits characters", Collides, IsAbsentOrFalse },
    { "max_rays", "Rays per frame", Collides, IsNumberAt<0.0> },
    { "out_of_rays", "Out of rays", Collides,
      [](const JsonValue* value) { return value == nullptr || (value->IsString() && value->AsString() == "skip"); } },
    { "contact_effect", "Contact effect", Collides, IsAbsentOrEmpty },
    { "contact_chance", "Contact chance", NamesAContactEffect, IsNumberAt<1.0> },
    { "rotation", "Rotation", Turns, IsAbsentOrStill },
    { "spin", "Spin", Turns, IsAbsentOrStill },
    { "stretch", "Stretch", Stretches, IsNumberAt<0.05> },
    { "max_stretch", "Longest stretch", Stretches, IsNumberAt<1.0> },
};

const ContextualField kEffectContextual[] = {
    { "far_rate", "Far rate",
      [](const JsonValue& effect) { return NumberOr(FindMember(effect, "far_distance"), 0.0) > 0.0; }, IsNumberAt<0.0> },
};

constexpr std::string_view kBlendLabel = "Blend: alpha (0) to additive (1)";

// A record's fields as a designer looks for them; the first group starts open.
struct FieldGroup
{
    std::string_view Key;
    std::string_view Label;
    std::initializer_list<std::string_view> Members;
};

const FieldGroup kEmitterGroups[] = {
    { "emission", "Emission",
      { "max_particles", "rate", "per_metre", "delay", "duration", "loop", "bursts" } },
    { "spawn", "Spawn", { "shape", "radius", "angle", "lifetime", "speed", "size", "rotation", "spin" } },
    { "motion", "Motion",
      { "gravity", "acceleration", "drag", "inherit_velocity", "wind", "turbulence", "turbulence_frequency" } },
    { "collision", "Collision",
      { "collides", "on_contact", "restitution", "friction", "bounces_per_step", "hits_characters", "max_rays",
        "out_of_rays", "contact_effect", "contact_chance" } },
    { "life", "Over life", { "size_over_life", "opacity_over_life", "color_over_life" } },
    { "look", "Look",
      { "render", "mesh", "orient", "texture", "flipbook", "additive", "emissive", "sort", "facing", "stretch",
        "max_stretch" } },
};

const FieldGroup kEffectGroups[] = {
    { "detail", "Level of detail", { "when_unseen", "far_distance", "far_rate" } },
};

constexpr std::string_view kCurveMembers[] = { "size_over_life", "opacity_over_life", "color_over_life" };
constexpr std::string_view kCurveLabels[] = { "Size over life", "Opacity over life", "Colour over life" };

// The member a row of the emitter `prefix` is about, its problem note included.
std::string_view MemberOf(std::string_view key, std::string_view prefix)
{
    if (!key.starts_with(prefix))
        return {};
    std::string_view member = key.substr(prefix.size());
    if (member.ends_with('!') || member.ends_with('?'))
        member.remove_suffix(1);
    return member;
}

template <std::size_t N>
void Group(PropertyNode& node, const FieldGroup (&table)[N])
{
    const std::string prefix = node.Key + ".";
    std::vector<PropertyNode> kept;
    std::vector<PropertyNode> groups;
    for (const FieldGroup& group : table)
        groups.push_back(PropertyNode{ .Key = node.Key + "/" + std::string(group.Key),
                                       .Descriptor = { .Kind = PropertyKind::Group,
                                                       .Label = std::string(group.Label),
                                                       .Folded = &group != &table[0] } });
    for (PropertyNode& child : node.Children)
    {
        const std::string_view member = MemberOf(child.Key, prefix);
        const auto group = std::ranges::find_if(table, [&](const FieldGroup& candidate) {
            return std::ranges::find(candidate.Members, member) != candidate.Members.end();
        });
        if (group == std::end(table))
            kept.push_back(std::move(child));
        else
            groups[static_cast<std::size_t>(group - std::begin(table))].Children.push_back(std::move(child));
    }
    for (PropertyNode& group : groups)
        if (!group.Children.empty())
            kept.push_back(std::move(group));
    node.Children = std::move(kept);
}

void LeaveCurvesToTheLanes(PropertyNode& node)
{
    const std::string prefix = node.Key + ".";
    std::erase_if(node.Children, [&](const PropertyNode& child) {
        return std::ranges::find(kCurveMembers, MemberOf(child.Key, prefix)) != std::end(kCurveMembers);
    });
    for (PropertyVerb& verb : node.Descriptor.Verbs)
        if (verb.Id == "add")
            for (const std::string_view label : kCurveLabels)
                std::erase(verb.Choices, std::string(label));
}

template <std::size_t N>
void HideWhereItDoesNotApply(PropertyNode& node, const JsonValue& record, const ContextualField (&table)[N])
{
    for (const ContextualField& field : table)
    {
        if (field.Applies(record))
            continue;
        const std::string key = node.Key + "." + std::string(field.Member);
        if (field.AtDefault(FindMember(record, field.Member)))
            std::erase_if(node.Children, [&](const PropertyNode& child) { return child.Key == key; });
        for (PropertyVerb& verb : node.Descriptor.Verbs)
            if (verb.Id == "add")
                std::erase(verb.Choices, std::string(field.Label));
    }
}

void DropEmptyAdd(PropertyNode& node)
{
    std::erase_if(node.Descriptor.Verbs, [](const PropertyVerb& verb) { return verb.Id == "add" && verb.Choices.empty(); });
}

void RefineEmitter(PropertyNode& node, const JsonValue& emitter, ParticleCurveFields curves)
{
    HideWhereItDoesNotApply(node, emitter, kEmitterContextual);
    if (curves == ParticleCurveFields::InLanes)
        LeaveCurvesToTheLanes(node);
    DropEmptyAdd(node);
    for (PropertyNode& child : node.Children)
        if (child.Key == node.Key + ".additive")
            child.Descriptor.Label = std::string(kBlendLabel);
    Group(node, kEmitterGroups);
}

void RefineEffect(PropertyNode& node, const JsonValue& effect)
{
    HideWhereItDoesNotApply(node, effect, kEffectContextual);
    DropEmptyAdd(node);
    Group(node, kEffectGroups);
}

void Refine(std::vector<PropertyNode>& nodes, const JsonValue& data, ParticleCurveFields curves)
{
    for (PropertyNode& node : nodes)
    {
        if (node.Key == kDataPathRoot)
            RefineEffect(node, data);
        const std::optional<std::string_view> parent = DataPathParent(node.Key);
        const std::optional<std::size_t> index = DataPathLastIndex(node.Key);
        if (parent && index && *parent == std::string(kDataPathRoot) + ".emitters")
        {
            if (const JsonValue* emitter = ParticleEmitterAt(data, *index))
                RefineEmitter(node, *emitter, curves);
            continue;
        }
        Refine(node.Children, data, curves);
    }
}

class ParticleSubtypeAuthoring final : public IDataSubtypeAuthoring
{
public:
    explicit ParticleSubtypeAuthoring(ParticleCurveFields curves)
        : Curves(curves)
    {
    }

    [[nodiscard]] std::string_view Subtype() const override { return kParticleEffectType; }

    void Refine(std::vector<PropertyNode>& nodes, const DataDocument& document, const DataSchema&) const override
    {
        if (const JsonValue* data = document.Composes() ? &document.ComposedData() : document.Data())
            ::Refine(nodes, *data, Curves);
    }

private:
    ParticleCurveFields Curves;
};
} // namespace

bool IsParticleEmitterFieldOffered(const JsonValue& emitter, std::string_view member)
{
    const auto field = std::ranges::find(kEmitterContextual, member, &ContextualField::Member);
    return field == std::end(kEmitterContextual) || field->Applies(emitter)
        || !field->AtDefault(FindMember(emitter, member));
}

void RegisterParticleSubtypeAuthoring(DataSubtypeAuthoringRegistry& registry, ParticleCurveFields curves)
{
    (void)registry.Register(std::make_unique<ParticleSubtypeAuthoring>(curves));
}
