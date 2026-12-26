#include "authoring/ParticleSubtypeAuthoring.h"

#include "authoring/ParticleEmitterEdits.h"
#include "data/DataDocument.h"
#include "data/DataPath.h"
#include "data/DataProperties.h"
#include "data/DataSubtypeAuthoring.h"

#include <core/metadata/DataSchema.h>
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
// What the compiler makes of a kind of record's members.
struct RecordFieldRules
{
    ParticleFieldUse (*Use)(const JsonValue& record, std::string_view member);
    bool (*Refused)(const JsonValue& record, std::string_view member);
};

constexpr RecordFieldRules kEmitterRules{ ParticleEmitterFieldUse, IsParticleEmitterValueRefused };
constexpr RecordFieldRules kEffectRules{ ParticleEffectFieldUse, IsParticleEffectValueRefused };

bool IsOffered(const JsonValue& record, std::string_view member, RecordFieldRules rules)
{
    return rules.Use(record, member) == ParticleFieldUse::Read || rules.Refused(record, member);
}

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
        "out_of_rays", "contact_effect", "contact_mark", "contact_chance" } },
    { "life", "Over life", { "size_over_life", "opacity_over_life", "color_over_life" } },
    { "look", "Look",
      { "render", "mesh", "orient", "texture", "flipbook", "additive", "emissive", "lit", "soft", "sort", "facing",
        "facing_axis", "stretch", "max_stretch" } },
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

void HideWhereItDoesNotApply(PropertyNode& node, const JsonValue& record, const DataFieldSchema& schema,
                             RecordFieldRules rules)
{
    for (const DataFieldSchema& field : schema.Children)
    {
        if (rules.Use(record, field.Key) == ParticleFieldUse::Read)
            continue;
        const std::string key = node.Key + "." + field.Key;
        if (!rules.Refused(record, field.Key))
            std::erase_if(node.Children, [&](const PropertyNode& child) { return child.Key == key; });
        for (PropertyVerb& verb : node.Descriptor.Verbs)
            if (verb.Id == "add")
                std::erase(verb.Choices, DataFieldDisplayName(field));
    }
}

void DropEmptyAdd(PropertyNode& node)
{
    std::erase_if(node.Descriptor.Verbs, [](const PropertyVerb& verb) { return verb.Id == "add" && verb.Choices.empty(); });
}

void RefineEmitter(PropertyNode& node, const JsonValue& emitter, const DataFieldSchema& schema,
                   ParticleCurveFields curves)
{
    HideWhereItDoesNotApply(node, emitter, schema, kEmitterRules);
    if (curves == ParticleCurveFields::InLanes)
        LeaveCurvesToTheLanes(node);
    DropEmptyAdd(node);
    for (PropertyNode& child : node.Children)
        if (child.Key == node.Key + ".additive")
            child.Descriptor.Label = std::string(kBlendLabel);
    Group(node, kEmitterGroups);
}

void RefineEffect(PropertyNode& node, const JsonValue& effect, const DataFieldSchema& schema)
{
    HideWhereItDoesNotApply(node, effect, schema, kEffectRules);
    DropEmptyAdd(node);
    Group(node, kEffectGroups);
}

void Refine(std::vector<PropertyNode>& nodes, const JsonValue& data, const DataSchema& schema,
            const DataFieldSchema& emitterSchema, ParticleCurveFields curves)
{
    for (PropertyNode& node : nodes)
    {
        if (node.Key == kDataPathRoot)
            RefineEffect(node, data, schema.Root);
        const std::optional<std::string_view> parent = DataPathParent(node.Key);
        const std::optional<std::size_t> index = DataPathLastIndex(node.Key);
        if (parent && index && *parent == std::string(kDataPathRoot) + ".emitters")
        {
            if (const JsonValue* emitter = ParticleEmitterAt(data, *index))
                RefineEmitter(node, *emitter, emitterSchema, curves);
            continue;
        }
        Refine(node.Children, data, schema, emitterSchema, curves);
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

    void Refine(std::vector<PropertyNode>& nodes, const DataDocument& document, const DataSchema& schema) const override
    {
        const JsonValue* data = document.Composes() ? &document.ComposedData() : document.Data();
        const DataFieldSchema* emitterSchema = ParticleEmitterSchema(schema);
        if (data != nullptr && emitterSchema != nullptr)
            ::Refine(nodes, *data, schema, *emitterSchema, Curves);
    }

private:
    ParticleCurveFields Curves;
};
} // namespace

bool IsParticleEmitterFieldOffered(const JsonValue& emitter, std::string_view member)
{
    return IsOffered(emitter, member, kEmitterRules);
}

void RegisterParticleSubtypeAuthoring(DataSubtypeAuthoringRegistry& registry, ParticleCurveFields curves)
{
    (void)registry.Register(std::make_unique<ParticleSubtypeAuthoring>(curves));
}
