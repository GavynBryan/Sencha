#pragma once

#include "scene_source/SceneSourceDocument.h"

#include <core/composition/Composition.h>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

//=============================================================================
// ResolveSceneComposition
//
// Expands one scene source and its nested instances into a deterministic flat
// entity list -- the one operation the editor projection and the cook both
// consume, so the two can never disagree about what a placement means.
//
// Every instance gets a synthetic root entity whose identity IS the instance
// id: the placement transform is that root's local transform, source roots
// parent to it, and composition happens through ordinary transform propagation
// rather than matrix math here. One rule for every source, single-root or not,
// and the root is the one addressable entity a placement is.
//
// Identity follows decision D3: an expanded entity's id is looked up in the
// placement's recorded EntityIds by its path relative to the instance -- never
// derived. A path with no recorded id is reported in MissingIds and its
// subtree is left out: the editor mints and records, then resolves again; a
// cook refuses, because a cook must never mint.
//
// Overrides apply inner-to-outer: a source's own instances resolve first
// (carrying that source's overrides), then the containing placement's patch,
// add, remove, added entities, and suppressions apply over the result.
// Override paths that match nothing are reported in DanglingOverrides and
// otherwise ignored -- they stay authored in the record, visible, and it is
// the cook that fails on them.
//=============================================================================

struct ResolvedSceneEntity
{
    PersistentEntityId Id;
    PersistentEntityId Parent; // invalid = a root of the resolved scene
    // Address relative to the resolving document: [entityId] for a local,
    // [instanceId, ...] walking inward for expanded content.
    SceneElementPath Path;
    // The innermost instance this entity came from; invalid for locals.
    SceneInstanceId Instance;
    bool IsInstanceRoot = false;
    bool IsInherited = false;
    // True when the RESOLVING document's own placement record added this
    // entity (D4). An inner document's additions arrive as ordinary members:
    // the outer document overrides them, it does not own them.
    bool IsAdded = false;
    bool Hidden = false;
    bool Locked = false;
    Json5Value Components;
    // The same components as the entity's SOURCE defines them, before the
    // resolving document's own overrides are merged on. This is the baseline
    // an override is measured against: diffing live state against the
    // post-override values would make an override already recorded look like
    // no override at all, and the harvest would drop it.
    Json5Value SourceComponents;
    // Where each value of an inherited entity's SourceComponents came from, when asked for.
    CompositionProvenance SourceProvenance;
    // What the resolving document's own patch states over SourceComponents,
    // as written: its values are that document's, whatever they equal.
    Json5Value Overrides;
    // The brush-mesh sidecar of the document that defined this entity, so a
    // consumer instantiating a brush component can fetch the geometry it
    // names. Non-owning; valid while the source lookup's documents are.
    const Json5Value* SourceBrushMeshes = nullptr;
    // The settings of that same document, for whatever its ids are relative to.
    const Json5Value* SourceSettings = nullptr;
    CompositionProvenance Provenance;
    std::vector<std::string> RemovedComponents;
};

struct SceneCompositionResult
{
    std::vector<ResolvedSceneEntity> Entities;
    // Paths (relative to their instance) the placement has no minted id for,
    // with the instance they belong to. Non-empty means the source grew since
    // the placement was recorded.
    std::vector<std::pair<SceneInstanceId, SceneElementPath>> MissingIds;
    // Override targets that matched nothing, as "<instance>: <path>" text.
    std::vector<std::string> DanglingOverrides;
    std::vector<CompositionDiagnostic> Diagnostics;
    std::vector<std::string> Sources;
};

// Where the resolver finds a source scene by its asset://...sscene reference.
// A real boundary with three sides today: the editor's open-document cache,
// the cook's file loading, and test fixtures.
class ISceneSourceLookup
{
public:
    virtual ~ISceneSourceLookup() = default;
    [[nodiscard]] virtual const SceneSourceDocument* Find(std::string_view assetPath) = 0;
};

class ISceneComponentRules
{
public:
    virtual ~ISceneComponentRules() = default;
    // Which lists of each component merge by which member: one optional child per component key.
    [[nodiscard]] virtual const DataFieldSchema& EntitySchema() const = 0;
    [[nodiscard]] virtual std::vector<std::string> OwedBy(std::string_view component) const = 0;
    [[nodiscard]] virtual bool IsRemovable(std::string_view component) const = 0;
};

struct SceneCompositionOptions
{
    bool Provenance = false;
};

// Every field of `value` that names an entity, as the text it is written as; `visit` may rewrite it.
void VisitEntityReferences(Json5Value& value, const DataFieldSchema& schema,
                           const std::function<void(std::string&)>& visit);

[[nodiscard]] std::optional<SceneCompositionResult> ResolveSceneComposition(
    const SceneSourceDocument& root,
    ISceneSourceLookup& sources,
    std::string* error = nullptr,
    const ISceneComponentRules* rules = nullptr,
    SceneCompositionOptions options = {});
