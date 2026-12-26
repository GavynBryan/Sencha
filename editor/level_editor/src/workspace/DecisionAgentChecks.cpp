#include "workspace/DecisionAgentChecks.h"

#include "data/DataDocumentStore.h"
#include "decision/DecisionProfileData.h"
#include "document/AssetFieldIo.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"

#include <assets/runtime/RuntimeAssets.h>
#include <authored/WorldVocabulary.h>
#include <core/text/JoinText.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <world/registry/Registry.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <format>
#include <utility>

DecisionAgentChecks::DecisionAgentChecks(RuntimeAssets& assets, const DataDocumentStore& documents)
    : Assets(assets)
    , Documents(documents)
{
}

std::span<const DecisionAgentCheck> DecisionAgentChecks::Of(const EditorDocument& document)
{
    if (Refresh(document))
    {
        Checked.clear();
        for (const auto& [entity, path] : ProfilesIn(document))
            Checked.push_back(Check(document, entity, path));
    }
    return Checked;
}

bool DecisionAgentChecks::Refresh(const EditorDocument& document)
{
    const bool anotherScene = Scene != document.GetRegistry().Id;
    // A table is bound to the queries and tags of one scene's World.
    if (anotherScene)
        Profiles.clear();
    const std::uint64_t structure = document.GetRegistry().Components.StructuralVersion();
    bool changed = anotherScene || SceneRevision != document.Revision() || SceneStructure != structure;
    const bool dataChanged = DataRevision != Documents.Revision();
    Scene = document.GetRegistry().Id;
    SceneRevision = document.Revision();
    SceneStructure = structure;
    DataRevision = Documents.Revision();
    for (auto& [path, bound] : Profiles)
    {
        if (dataChanged)
            if (std::optional<DecisionProfile> profile = ReadDecisionProfile(Documents, path); profile != bound.Profile)
            {
                bound = { .Profile = profile, .Tactics = profile ? TacticTable(*profile) : TacticTable() };
                changed = true;
            }
        changed |= Bind(document, path, bound);
    }
    return changed;
}

bool DecisionAgentChecks::Bind(const EditorDocument& document, const std::string& path, BoundProfile& bound)
{
    if (!bound.Profile)
    {
        bound.Problem = std::format("has decision profile '{}', which does not read", path);
        return false;
    }
    const World& world = document.GetRegistry().Components;
    std::vector<std::string> errors;
    if (bound.Tactics.Update(Assets, FindAuthoredQueryRegistry(world), world.TryGetResource<GameplayTagRegistry>(), errors)
        != LeasedBindingStep::Rebound)
        return false;
    bound.Problem = bound.Tactics.Table() != nullptr
                      ? std::string()
                      : std::format("has decision profile '{}', whose tactics do not fit together: {}", path,
                                    JoinText(errors, "; "));
    return true;
}

bool DecisionAgentChecks::TakesDecisionProfile(std::string_view dataSubtype) const
{
    const DataSchema* schema = Documents.SchemaOf(dataSubtype);
    return schema != nullptr && HoldsDecisionProfile(*schema);
}

std::map<EntityId, std::string> DecisionAgentChecks::ProfilesIn(const EditorDocument& document) const
{
    std::map<EntityId, std::string> profiles;
    const World& world = document.GetRegistry().Components;
    for (const auto& serializer : EditorSceneSerializers().Entries())
    {
        const ComponentId component = world.GetComponentIdByType(serializer->TypeId());
        if (component == InvalidComponentId)
            continue;
        for (const RuntimeField& field : serializer->RuntimeFields())
        {
            if (field.Asset != AssetType::Data || field.Arity != AssetArity::Single || !TakesDecisionProfile(field.DataSubtype))
                continue;
            for (const EntityId entity : world.GetAliveEntities())
                if (const auto* bytes = static_cast<const std::byte*>(world.GetComponentRaw(entity, component)))
                {
                    const AssetFieldValue named =
                        ReadAssetField(Assets.Assets, field.Asset, field.Arity, bytes + field.Offset);
                    profiles.emplace(entity, named.Refs.empty() ? std::string() : named.Refs.front().Path);
                }
        }
    }
    return profiles;
}

DecisionAgentCheck DecisionAgentChecks::Check(const EditorDocument& document, EntityId entity, const std::string& path)
{
    DecisionAgentCheck check{ .Entity = entity, .Profile = path };
    if (path.empty())
        return check;
    const auto [found, added] = Profiles.try_emplace(path);
    BoundProfile& bound = found->second;
    if (added)
    {
        bound.Profile = ReadDecisionProfile(Documents, path);
        if (bound.Profile)
            bound.Tactics = TacticTable(*bound.Profile);
        (void)Bind(document, path, bound);
    }
    check.Unread = bound.Problem;
    if (bound.Profile)
        check.Lacks = FindDecisionAgentLacks(document.GetRegistry().Components, entity, *bound.Profile, bound.Tactics);
    return check;
}
