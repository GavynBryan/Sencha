#include "scene_source/SceneComposition.h"

#include "scene_source/Json5Composition.h"

#include <core/composition/CompositionChain.h>

#include <algorithm>
#include <cassert>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace
{
    // Paths key the per-instance lookups below; hashing the elements directly
    // keeps the hot loops free of ToString() string builds.
    struct PathHash
    {
        [[nodiscard]] std::size_t operator()(const SceneElementPath& path) const
        {
            std::size_t seed = path.Elements.size();
            for (const std::uint64_t element : path.Elements)
                seed ^= std::hash<std::uint64_t>{}(element)
                     + 0x9e3779b97f4a7c15ull + (seed << 6) + (seed >> 2);
            return seed;
        }
    };

    bool Fail(std::string* error, std::string message)
    {
        if (error != nullptr)
            *error = std::move(message);
        return false;
    }

    // How an override that matched nothing is reported: the placement that
    // carried it and the inner path it aimed at.
    [[nodiscard]] std::string DanglingText(const SceneInstanceRecord& instance,
                                           const SceneElementPath& path)
    {
        return SceneIdText(instance.Id.Value) + ": " + path.ToString();
    }

    // The instance root's transform component, in exactly the shape
    // TypeSchema<LocalTransform> serializes ("Transform": { local: ... }), so
    // downstream consumers load it like any authored transform. The inner
    // shape is the format's own.
    [[nodiscard]] Json5Value PlacementComponents(const Transform3f& placement)
    {
        Json5Value transform = Json5Value::MakeObject();
        transform.Members.emplace_back("local", TransformToJson5(placement));
        Json5Value components = Json5Value::MakeObject();
        components.Members.emplace_back("Transform", std::move(transform));
        return components;
    }

    [[nodiscard]] std::vector<std::string> SplitRemovals(const Json5Value& patch, Json5Value& rest)
    {
        std::vector<std::string> removed;
        rest = Json5Value::MakeObject();
        if (patch.IsObject())
            for (const Json5Value::Member& member : patch.Members)
            {
                if (member.second.IsNull())
                    removed.push_back(member.first);
                else
                    rest.Members.push_back(member);
            }
        return removed;
    }

    using EntityRemovals = std::vector<std::pair<ResolvedSceneEntity*, std::vector<std::string>>>;

    CompositionDiagnostic AtEntity(CompositionDiagnostic diagnostic, PersistentEntityId entity)
    {
        diagnostic.Path = SceneIdText(entity.Value) + diagnostic.Path.substr(1);
        return diagnostic;
    }

    //-------------------------------------------------------------------------
    // SourceIndex
    //
    // The three lookups every phase of an expansion addresses the source's
    // content through: which inner entity a path names, which identity the
    // placement minted for that path, and which entity an id belongs to.
    //
    // Built once, before any override runs. The override pass rewrites
    // component trees and nothing else -- no entity is added, dropped, or
    // reordered -- so the indices and the pointers both stay valid across it.
    //-------------------------------------------------------------------------
    struct SourceIndex
    {
        std::unordered_map<SceneElementPath, PersistentEntityId, PathHash> MintedByPath;
        std::unordered_map<SceneElementPath, std::size_t, PathHash>        ByPath;
        std::unordered_map<std::uint64_t, const ResolvedSceneEntity*>      ById;

        [[nodiscard]] static SourceIndex Build(const SceneInstanceRecord& instance,
                                               const SceneCompositionResult& inner)
        {
            SourceIndex index;
            for (const auto& [path, minted] : instance.EntityIds)
                index.MintedByPath.emplace(path, minted);

            index.ByPath.reserve(inner.Entities.size());
            index.ById.reserve(inner.Entities.size());
            for (std::size_t i = 0; i < inner.Entities.size(); ++i)
            {
                index.ByPath.emplace(inner.Entities[i].Path, i);
                index.ById.emplace(inner.Entities[i].Id.Value, &inner.Entities[i]);
            }
            return index;
        }

        [[nodiscard]] ResolvedSceneEntity* At(SceneCompositionResult& inner,
                                              const SceneElementPath& path) const
        {
            const auto found = ByPath.find(path);
            return found != ByPath.end() ? &inner.Entities[found->second] : nullptr;
        }
    };

    class Resolver
    {
    public:
        Resolver(ISceneSourceLookup& sources, std::string* error, const ISceneComponentRules* rules,
                 SceneCompositionOptions options)
            : Sources(sources)
            , Error(error)
            , Rules(rules)
            , Options(options)
        {
        }

        [[nodiscard]] bool ResolveOutermost(const SceneSourceDocument& document, SceneCompositionResult& out)
        {
            (void)Chain.Enter({});
            const bool resolved = Resolve(document, out);
            Chain.Leave();
            return resolved;
        }

    private:
        [[nodiscard]] bool Resolve(const SceneSourceDocument& document,
                                   SceneCompositionResult& out,
                                   std::string_view asset = {})
        {
            std::unordered_set<std::uint64_t> inherited;
            std::unordered_set<std::uint64_t> orphaned;
            if (!document.Extends.empty())
            {
                SceneCompositionResult base;
                if (!ResolveNested(document.Extends, Unresolved(asset, "$.extends", document.Extends), base, out))
                    return false;
                for (ResolvedSceneEntity& entity : base.Entities)
                {
                    entity.IsInherited = true;
                    entity.Instance = {};
                    entity.IsInstanceRoot = false;
                    entity.IsAdded = false;
                    entity.Path.Elements = { entity.Id.Value };
                    inherited.insert(entity.Id.Value);
                    out.Entities.push_back(std::move(entity));
                }
                if (!CheckLocalsAgainst(document, inherited, orphaned, out))
                    return false;
            }
            for (const SceneSourceEntity& entity : document.Entities)
            {
                ResolvedSceneEntity resolved;
                resolved.Id = entity.Id;
                resolved.Parent = orphaned.contains(entity.Id.Value) ? PersistentEntityId{} : entity.Parent;
                resolved.Path.Elements = { entity.Id.Value };
                resolved.Hidden = entity.Hidden;
                resolved.Locked = entity.Locked;
                resolved.Components = entity.Components;
                resolved.SourceComponents = entity.Components;
                resolved.SourceBrushMeshes = &document.BrushMeshes;
                resolved.SourceSettings = &document.Settings;
                out.Entities.push_back(std::move(resolved));
            }
            if (!ComposeLayers(document, asset, out))
                return false;
            for (const SceneInstanceRecord& instance : document.Instances)
                if (!Expand(instance, asset, out))
                    return false;
            return true;
        }

        struct ResolvedSource
        {
            SceneCompositionResult Result;
            std::size_t Height = 0;
        };

        ISceneSourceLookup& Sources;
        std::string* Error = nullptr;
        const ISceneComponentRules* Rules = nullptr;
        SceneCompositionOptions Options;
        CompositionChain Chain;
        std::size_t Deepest = 0;
        std::unordered_map<std::string, ResolvedSource> Resolved;
        DataFieldSchema Entity = MakeDataField(DataFieldKind::Record, {}, {});

        [[nodiscard]] const DataFieldSchema& EntitySchema() const
        {
            return Rules != nullptr ? Rules->EntitySchema() : Entity;
        }

        [[nodiscard]] bool ResolveNested(const std::string& path, const std::string& unresolved,
                                         SceneCompositionResult& nested, SceneCompositionResult& out)
        {
            if (const auto hit = Resolved.find(path); hit != Resolved.end())
            {
                if (std::optional<std::string> refusal = Chain.RefusesBeneath(path, hit->second.Height))
                    return Fail(Error, std::move(*refusal));
                Deepest = std::max(Deepest, Chain.Depth() + hit->second.Height);
                nested = hit->second.Result;
            }
            else if (!ResolveFirst(path, unresolved, nested))
                return false;
            out.MissingIds.insert(out.MissingIds.end(), nested.MissingIds.begin(), nested.MissingIds.end());
            out.DanglingOverrides.insert(out.DanglingOverrides.end(), nested.DanglingOverrides.begin(),
                                         nested.DanglingOverrides.end());
            out.Diagnostics.insert(out.Diagnostics.end(), nested.Diagnostics.begin(), nested.Diagnostics.end());
            NoteSources(path, nested, out);
            return true;
        }

        [[nodiscard]] bool ResolveFirst(const std::string& path, const std::string& unresolved,
                                        SceneCompositionResult& nested)
        {
            const SceneSourceDocument* document = Sources.Find(path);
            if (document == nullptr)
                return Fail(Error, unresolved);
            if (std::optional<std::string> refusal = Chain.Enter(path))
                return Fail(Error, std::move(*refusal));
            const std::size_t above = Chain.Depth() - 1;
            const std::size_t outer = std::exchange(Deepest, Chain.Depth());
            const bool resolved = Resolve(*document, nested, path);
            Chain.Leave();
            const std::size_t height = Deepest - above;
            Deepest = std::max(outer, Deepest);
            if (resolved)
                Resolved.emplace(path, ResolvedSource{ nested, height });
            return resolved;
        }

        [[nodiscard]] static std::string Unresolved(std::string_view referrer, std::string_view field,
                                                    std::string_view path)
        {
            return (referrer.empty() ? std::string("the document") : "'" + std::string(referrer) + "'") + ": "
                + std::string(field) + " names '" + std::string(path) + "', which did not resolve";
        }

        static void NoteSources(const std::string& path, const SceneCompositionResult& nested,
                                SceneCompositionResult& out)
        {
            for (const std::string& source : nested.Sources)
                if (std::ranges::find(out.Sources, source) == out.Sources.end())
                    out.Sources.push_back(source);
            if (std::ranges::find(out.Sources, path) == out.Sources.end())
                out.Sources.push_back(path);
        }

        [[nodiscard]] bool CheckLocalsAgainst(const SceneSourceDocument& document,
                                              const std::unordered_set<std::uint64_t>& inherited,
                                              std::unordered_set<std::uint64_t>& orphaned,
                                              SceneCompositionResult& out) const
        {
            std::unordered_set<std::uint64_t> parentable = inherited;
            for (const SceneSourceEntity& entity : document.Entities)
            {
                if (inherited.contains(entity.Id.Value))
                    return Fail(Error, "entity " + SceneIdText(entity.Id.Value) + " is inherited from '"
                        + document.Extends + "'; a local entity cannot reuse its id");
                parentable.insert(entity.Id.Value);
            }
            for (const SceneInstanceRecord& instance : document.Instances)
            {
                parentable.insert(instance.Id.Value);
                for (const auto& [path, member] : instance.EntityIds)
                    parentable.insert(member.Value);
                for (const SceneAddedEntity& added : instance.AddedEntities)
                    parentable.insert(added.Id.Value);
            }
            const auto check = [&](std::uint64_t id, PersistentEntityId parent) {
                if (!parent.IsValid() || parentable.contains(parent.Value))
                    return;
                out.Diagnostics.push_back({ "dangling_parent", SceneIdText(id), document.Extends,
                                            "its parent " + SceneIdText(parent.Value) + " is no longer in the base" });
                orphaned.insert(id);
            };
            for (const SceneSourceEntity& entity : document.Entities)
                check(entity.Id.Value, entity.Parent);
            for (const SceneInstanceRecord& instance : document.Instances)
                check(instance.Id.Value, instance.Parent);
            return true;
        }

        // A document's own objects stand beside what it inherits, not in its place.
        [[nodiscard]] static const ResolvedSceneEntity* InheritedRootOf(const SceneCompositionResult& out)
        {
            const ResolvedSceneEntity* root = nullptr;
            for (const ResolvedSceneEntity& entity : out.Entities)
            {
                if (entity.Parent.IsValid() || !entity.IsInherited)
                    continue;
                if (root != nullptr)
                    return nullptr;
                root = &entity;
            }
            return root;
        }

        struct FragmentLayer
        {
            std::uint64_t Target = 0;
            Json5Value Components;
            std::string Asset;
        };

        // False when nothing can be resolved at all; a fragment that is no use is reported and left out.
        [[nodiscard]] bool AddFragment(const SceneSourceDocument& document, std::size_t index, std::string_view asset,
                                       std::vector<FragmentLayer>& fragments, SceneCompositionResult& out)
        {
            const SceneFragmentInclude& include = document.Includes[index];
            const std::string field = "$.includes[" + std::to_string(index) + "]";
            SceneCompositionResult fragment;
            if (!ResolveNested(include.Fragment, Unresolved(asset, field, include.Fragment), fragment, out))
                return false;
            if (fragment.Entities.size() != 1)
            {
                out.Diagnostics.push_back({ "fragment_shape", field, std::string(asset),
                                            "'" + include.Fragment + "' is not one entity; a fragment is" });
                return true;
            }
            if (const SceneSourceDocument* source = Sources.Find(include.Fragment);
                source != nullptr && !source->Extends.empty())
            {
                out.Diagnostics.push_back({ "include_extends", field, std::string(asset),
                                            "'" + include.Fragment + "' extends '" + source->Extends
                                                + "'; include a fragment that states its values itself" });
                return true;
            }
            std::uint64_t target = include.Onto.Value;
            if (!include.Onto.IsValid())
            {
                const ResolvedSceneEntity* root = InheritedRootOf(out);
                if (root == nullptr && !document.Extends.empty())
                {
                    out.Diagnostics.push_back({ "fragment_target_unstated", field, std::string(asset),
                                                "there is no one root; name the entity it goes onto" });
                    return true;
                }
                target = root != nullptr ? root->Id.Value : 0;
            }
            const auto onto = std::ranges::find(out.Entities, PersistentEntityId{ target }, &ResolvedSceneEntity::Id);
            if (document.Extends.empty() || (onto != out.Entities.end() && !onto->IsInherited))
            {
                out.Diagnostics.push_back({ "fragment_target", field, std::string(asset),
                                            "a fragment goes onto an entity this prefab inherits" });
                return true;
            }
            fragments.push_back({ target, std::move(fragment.Entities.front().Components), include.Fragment });
            return true;
        }

        [[nodiscard]] bool ComposeLayers(const SceneSourceDocument& document, std::string_view asset,
                                         SceneCompositionResult& out)
        {
            if (document.Extends.empty() && document.Includes.empty() && document.InheritedPatches.empty())
                return true;
            std::vector<FragmentLayer> fragments;
            for (std::size_t i = 0; i < document.Includes.size(); ++i)
                if (!AddFragment(document, i, asset, fragments, out))
                    return false;

            EntityRemovals nulled;
            for (ResolvedSceneEntity& entity : out.Entities)
            {
                const auto patch = std::ranges::find(document.InheritedPatches, entity.Id,
                                                     &std::pair<PersistentEntityId, Json5Value>::first);
                const bool patched = patch != document.InheritedPatches.end() && entity.IsInherited;
                const bool included = std::ranges::any_of(
                    fragments, [&](const FragmentLayer& layer) { return layer.Target == entity.Id.Value; });
                if (!entity.IsInherited && !included)
                    continue;
                std::vector<std::string> names =
                    ComposeEntity(entity, patched ? &patch->second : nullptr, fragments, document, asset, out);
                if (!names.empty())
                    nulled.emplace_back(&entity, std::move(names));
            }
            for (const auto& [id, patch] : document.InheritedPatches)
            {
                const auto target = std::ranges::find(out.Entities, id, &ResolvedSceneEntity::Id);
                if (target == out.Entities.end() || !target->IsInherited)
                    out.DanglingOverrides.push_back("$.patch: " + SceneIdText(id.Value));
            }
            for (const FragmentLayer& layer : fragments)
                if (std::ranges::find(out.Entities, PersistentEntityId{ layer.Target }, &ResolvedSceneEntity::Id)
                    == out.Entities.end())
                    out.DanglingOverrides.push_back("$.includes onto " + SceneIdText(layer.Target));

            for (auto& [entity, names] : nulled)
                for (const std::string& absent : Remove(*entity, names, asset, out))
                    out.DanglingOverrides.push_back("$.patch: " + SceneIdText(entity->Id.Value) + "." + absent);
            return true;
        }

        [[nodiscard]] std::vector<std::string> ComposeEntity(ResolvedSceneEntity& entity, const Json5Value* patch,
                                                             const std::vector<FragmentLayer>& fragments,
                                                             const SceneSourceDocument& document,
                                                             std::string_view asset, SceneCompositionResult& out)
        {
            const Json5Value nothing = Json5Value::MakeObject();
            const Json5Value own = std::move(entity.Components);
            const Json5Value& stated = entity.IsInherited ? (patch != nullptr ? *patch : nothing) : own;
            Json5Value local;
            std::vector<std::string> nulled = SplitRemovals(stated, local);
            std::vector<CompositionLayerInput<Json5Value>> includes;
            for (const FragmentLayer& layer : fragments)
                if (layer.Target == entity.Id.Value)
                    includes.push_back({ &layer.Components, layer.Asset, nullptr });

            const CompositionLayerInput<Json5Value> base{ &own, document.Extends, &entity.Provenance };
            const CompositionLayerInput<Json5Value>* baseLayer = entity.IsInherited ? &base : nullptr;
            CompositionReport report;
            const CompositionPolicy policy{ .Schema = &EntitySchema(), .Provenance = Options.Provenance };
            entity.Components = ::ComposeLayers<Json5Value>(baseLayer, includes, { &local, asset, nullptr }, policy,
                                                            report, &entity.SourceComponents, &entity.SourceProvenance);
            entity.Provenance = std::move(report.Provenance);
            if (entity.IsInherited)
                entity.Overrides = std::move(local);
            for (CompositionDiagnostic& diagnostic : report.Diagnostics)
                out.Diagnostics.push_back(AtEntity(std::move(diagnostic), entity.Id));
            return nulled;
        }

        [[nodiscard]] std::vector<std::string> Remove(ResolvedSceneEntity& entity, const std::vector<std::string>& names,
                                                      std::string_view asset, SceneCompositionResult& out) const
        {
            const auto at = [&](const std::string& name) { return SceneIdText(entity.Id.Value) + "." + name; };
            std::vector<std::string> going;
            for (const std::string& name : names)
                if (Rules != nullptr && !Rules->IsRemovable(name))
                    out.Diagnostics.push_back(
                        { "not_removable", at(name), std::string(asset), "'" + name + "' cannot be removed" });
                else
                    going.push_back(name);
            for (bool kept = Rules != nullptr; kept;)
            {
                kept = false;
                for (const Json5Value::Member& held : entity.Components.Members)
                {
                    if (std::ranges::find(going, held.first) != going.end())
                        continue;
                    for (const std::string& owed : Rules->OwedBy(held.first))
                        if (const auto blocked = std::ranges::find(going, owed); blocked != going.end())
                        {
                            out.Diagnostics.push_back({ "removes_owed", at(owed), std::string(asset),
                                                        "'" + held.first + "' needs '" + owed
                                                            + "'; remove it too, or keep both" });
                            going.erase(blocked);
                            kept = true;
                        }
                }
            }
            std::vector<std::string> absent;
            for (const std::string& name : going)
            {
                if (std::erase_if(entity.Components.Members,
                                  [&](const Json5Value::Member& member) { return member.first == name; })
                    == 0)
                {
                    absent.push_back(name);
                    continue;
                }
                std::erase_if(entity.Provenance,
                              [&](const auto& origin) { return DataPathIsUnder(origin.first, "$." + name); });
                entity.RemovedComponents.push_back(name);
            }
            return absent;
        }

        // One placement: resolve what it points at, override it, and emit the
        // result into the outer scene under the placement's own identities.
        [[nodiscard]] bool Expand(const SceneInstanceRecord& instance, std::string_view asset,
                                  SceneCompositionResult& out)
        {
            SceneCompositionResult inner;
            if (!ResolveNested(instance.Source,
                               Unresolved(asset, "instance " + SceneIdText(instance.Id.Value) + " source", instance.Source),
                               inner, out))
                return false;

            const SourceIndex index = SourceIndex::Build(instance, inner);
            const std::unordered_set<std::uint64_t> suppressed =
                ApplyOverrides(instance, index, inner, out);

            EmitInstanceRoot(instance, out);
            const std::size_t firstSource = out.Entities.size();
            EmitSourceEntities(instance, index, suppressed, inner, out);
            RenameMemberReferences(instance, index, firstSource, out);
            EmitAddedEntities(instance, index, out);
            return true;
        }

        void RenameMemberReferences(const SceneInstanceRecord& instance, const SourceIndex& index,
                                    std::size_t firstSource, SceneCompositionResult& out)
        {
            if (Rules == nullptr)
                return;
            std::unordered_set<std::uint64_t> emitted;
            for (std::size_t i = firstSource; i < out.Entities.size(); ++i)
                emitted.insert(out.Entities[i].Id.Value);
            for (std::size_t i = firstSource; i < out.Entities.size(); ++i)
            {
                ResolvedSceneEntity& entity = out.Entities[i];
                VisitEntityReferences(entity.Components, EntitySchema(), [&](std::string& text) {
                    const std::optional<PersistentEntityId> named = PersistentEntityIdFromString(text);
                    const auto member = named ? index.ById.find(named->Value) : index.ById.end();
                    if (member == index.ById.end())
                        return;
                    const auto minted = index.MintedByPath.find(member->second->Path);
                    if (minted == index.MintedByPath.end() || !emitted.contains(minted->second.Value))
                    {
                        out.Diagnostics.push_back({ "dangling_member_reference", SceneIdText(entity.Id.Value),
                                                    instance.Source,
                                                    "names " + text + ", which this placement does not keep" });
                        return;
                    }
                    text = PersistentEntityIdToString(minted->second);
                });
            }
        }

        // The placement's edits, applied over the resolved source. Returns the
        // inner ids it suppressed, which the emit phase drops along with their
        // descendants. An override that matches no inner path is reported
        // rather than silently doing nothing forever.
        [[nodiscard]] std::unordered_set<std::uint64_t> ApplyOverrides(
            const SceneInstanceRecord& instance,
            const SourceIndex& index,
            SceneCompositionResult& inner,
            SceneCompositionResult& out)
        {
            std::unordered_set<std::uint64_t> suppressed;
            for (const SceneElementPath& path : instance.Suppressed)
            {
                if (const ResolvedSceneEntity* entity = index.At(inner, path))
                    suppressed.insert(entity->Id.Value);
                else
                    out.DanglingOverrides.push_back(DanglingText(instance, path));
            }

            const auto applyByPath =
                [&](const std::vector<std::pair<SceneElementPath, Json5Value>>& group,
                    auto&& apply)
            {
                for (const auto& [path, value] : group)
                {
                    if (ResolvedSceneEntity* entity = index.At(inner, path))
                        apply(*entity, value);
                    else
                        out.DanglingOverrides.push_back(DanglingText(instance, path));
                }
            };

            // Everything this placement inherited, before it overrides any of
            // it. Applied outward, so a nested instance's own overrides count
            // as part of the source the outer placement overrides.
            for (ResolvedSceneEntity& entity : inner.Entities)
            {
                entity.SourceComponents = entity.Components;
                entity.Overrides = Json5Value{};
            }

            EntityRemovals nulled;
            applyByPath(instance.Patches,
                [&](ResolvedSceneEntity& entity, const Json5Value& patch)
                {
                    Json5Value stated;
                    std::vector<std::string> names = SplitRemovals(patch, stated);
                    CompositionReport report;
                    ApplyCompositionPatch(entity.Components, stated, instance.Source, { .Schema = &EntitySchema() },
                                          report);
                    entity.Overrides = std::move(stated);
                    for (CompositionDiagnostic& diagnostic : report.Diagnostics)
                        out.Diagnostics.push_back(AtEntity(std::move(diagnostic), entity.Id));
                    if (!names.empty())
                        nulled.emplace_back(&entity, std::move(names));
                });
            for (auto& [entity, names] : nulled)
                (void)Remove(*entity, names, instance.Source, out);
            return suppressed;
        }

        // The synthetic instance root: the placement as an ordinary entity
        // whose identity is the instance id. Editing the placement is editing
        // this entity's transform; source roots hang from it.
        static void EmitInstanceRoot(const SceneInstanceRecord& instance,
                                     SceneCompositionResult& out)
        {
            ResolvedSceneEntity root;
            root.Id = PersistentEntityId{ instance.Id.Value };
            root.Parent = instance.Parent;
            root.Path.Elements = { instance.Id.Value };
            root.Instance = instance.Id;
            root.IsInstanceRoot = true;
            root.Components = PlacementComponents(instance.Placement);
            if (!instance.Name.empty())
            {
                Json5Value name = Json5Value::MakeObject();
                name.Members.emplace_back("value", Json5Value(instance.Name));
                root.Components.Members.emplace_back("name", std::move(name));
            }
            out.Entities.push_back(std::move(root));
        }

        // Remap and emit the expanded content, in two phases so the outcome
        // cannot depend on emission order: first the complete dropped set --
        // suppressed entities plus every path the placement has no minted id
        // for -- then the survivors, where an entity with any dropped ancestor
        // is out too, because a child must never outlive its branch.
        static void EmitSourceEntities(const SceneInstanceRecord& instance,
                                       const SourceIndex& index,
                                       const std::unordered_set<std::uint64_t>& suppressed,
                                       SceneCompositionResult& inner,
                                       SceneCompositionResult& out)
        {
            std::unordered_set<std::uint64_t> droppedIds = suppressed;
            for (const ResolvedSceneEntity& entity : inner.Entities)
            {
                if (!index.MintedByPath.contains(entity.Path))
                {
                    out.MissingIds.emplace_back(instance.Id, entity.Path);
                    droppedIds.insert(entity.Id.Value);
                }
            }

            // Drops only originate at seeds, so one bounded walk up the parent
            // chain against the complete seed set is already transitive.
            const auto isDropped = [&](const ResolvedSceneEntity& entity)
            {
                std::uint64_t current = entity.Id.Value;
                for (std::size_t steps = 0; steps <= inner.Entities.size(); ++steps)
                {
                    if (droppedIds.contains(current))
                        return true;
                    const auto found = index.ById.find(current);
                    if (found == index.ById.end() || !found->second->Parent.IsValid())
                        return false;
                    current = found->second->Parent.Value;
                }
                return false;
            };

            // The drop phase guarantees a minted id for every survivor and its
            // parent; a miss here is a resolver defect, degraded to a dangling
            // diagnostic rather than a throw on document open.
            const auto parentOf =
                [&](const ResolvedSceneEntity& child) -> const PersistentEntityId*
            {
                if (!child.Parent.IsValid())
                    return nullptr;
                const auto found = index.ById.find(child.Parent.Value);
                if (found == index.ById.end())
                    return nullptr;
                const auto parentMinted = index.MintedByPath.find(found->second->Path);
                return parentMinted != index.MintedByPath.end() ? &parentMinted->second
                                                                : nullptr;
            };

            for (ResolvedSceneEntity& entity : inner.Entities)
            {
                if (isDropped(entity))
                    continue;

                const auto minted = index.MintedByPath.find(entity.Path);
                const PersistentEntityId* parentId = parentOf(entity);
                assert(minted != index.MintedByPath.end());
                if (minted == index.MintedByPath.end()
                    || (entity.Parent.IsValid() && parentId == nullptr))
                {
                    out.DanglingOverrides.push_back(DanglingText(instance, entity.Path));
                    continue;
                }

                // The trees dominate the expansion's cost, and this scratch
                // dies with the call; hand them over instead of copying. The
                // small fields stay put -- descendants still resolve their
                // parent's path through the index.
                Json5Value components =
                    std::exchange(entity.Components, Json5Value{});
                Json5Value sourceComponents =
                    std::exchange(entity.SourceComponents, Json5Value{});
                ResolvedSceneEntity emitted = entity;
                emitted.Components = std::move(components);
                emitted.SourceComponents = std::move(sourceComponents);
                emitted.Id = minted->second;
                emitted.Parent = parentId != nullptr
                    ? *parentId
                    : PersistentEntityId{ instance.Id.Value };

                SceneElementPath outerPath;
                outerPath.Elements.reserve(1 + entity.Path.Elements.size());
                outerPath.Elements.push_back(instance.Id.Value);
                outerPath.Elements.insert(outerPath.Elements.end(),
                                          entity.Path.Elements.begin(),
                                          entity.Path.Elements.end());
                emitted.Path = std::move(outerPath);
                emitted.Instance = entity.Instance.IsValid() ? entity.Instance
                                                             : instance.Id;
                emitted.IsAdded = false; // an inner add is the inner record's
                out.Entities.push_back(std::move(emitted));
            }
        }

        // Entities this placement adds inside the instance (D4). Their ids are
        // recorded in the document like a local's; an empty parent path hangs
        // them from the instance root.
        static void EmitAddedEntities(const SceneInstanceRecord& instance,
                                      const SourceIndex& index,
                                      SceneCompositionResult& out)
        {
            for (const SceneAddedEntity& added : instance.AddedEntities)
            {
                ResolvedSceneEntity emitted;
                emitted.Id = added.Id;
                if (added.ParentPath.IsEmpty())
                {
                    emitted.Parent = PersistentEntityId{ instance.Id.Value };
                }
                else
                {
                    const auto minted = index.MintedByPath.find(added.ParentPath);
                    if (minted == index.MintedByPath.end())
                    {
                        out.DanglingOverrides.push_back(
                            DanglingText(instance, added.ParentPath));
                        continue;
                    }
                    emitted.Parent = minted->second;
                }
                emitted.Path.Elements = { instance.Id.Value, added.Id.Value };
                emitted.Instance = instance.Id;
                emitted.IsAdded = true;
                emitted.Components = added.Components;
                out.Entities.push_back(std::move(emitted));
            }
        }
    };
} // namespace

void VisitEntityReferences(Json5Value& value, const DataFieldSchema& schema,
                           const std::function<void(std::string&)>& visit)
{
    switch (schema.Kind)
    {
    case DataFieldKind::Entity:
        if (value.IsString())
            visit(value.Text);
        return;
    case DataFieldKind::Record:
        if (value.IsObject())
            for (Json5Value::Member& member : value.Members)
                if (const DataFieldSchema* child = FindChild(schema, member.first))
                    VisitEntityReferences(member.second, *child, visit);
        return;
    case DataFieldKind::Array:
        if (value.IsArray() && schema.Children.size() == 1)
            for (Json5Value& element : value.Elements)
                VisitEntityReferences(element, schema.Children.front(), visit);
        return;
    case DataFieldKind::Optional:
        if (!value.IsNull() && schema.Children.size() == 1)
            VisitEntityReferences(value, schema.Children.front(), visit);
        return;
    default:
        return;
    }
}

std::optional<SceneCompositionResult> ResolveSceneComposition(
    const SceneSourceDocument& root,
    ISceneSourceLookup& sources,
    std::string* error,
    const ISceneComponentRules* rules,
    SceneCompositionOptions options)
{
    SceneCompositionResult result;
    Resolver resolver(sources, error, rules, options);
    if (!resolver.ResolveOutermost(root, result))
        return std::nullopt;
    return result;
}
