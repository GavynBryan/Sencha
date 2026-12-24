#pragma once

#include <assets/scene/SceneCache.h>
#include <core/assets/AssetFormat.h>
#include <core/assets/AssetStager.h>
#include <core/logging/Logger.h>
#include <world/scene/SmapFormat.h>

#include <string>

class ComponentSerializerRegistry;
class LoggingProvider;

//=============================================================================
// SceneAssetLoader
//
// Staged-load contract for cooked scenes. Stage: bytes -> SmapContents checked
// against the serializer registry (ReadSmap); a component this build stores
// another way refuses there, and one that only gained or lost a field is
// logged at the commit. Commit: register with SceneCache; reload: replace a
// resident entry's contents. Payload type: SmapContents.
//
// The stage half declares no dependency edges: a .smap's dependency table
// carries paths whose types only the registry knows at load, while staged
// dependencies are typed by contract. Dependency warming therefore goes
// through AssetPreload over ResolveSmapDependencyPaths, exactly as the zone
// path drives it.
//=============================================================================
class SceneAssetLoader final : public IAssetStager
{
public:
    static constexpr AssetFormatRange kReads = AssetFormatRange::Only(kSmapVersion);

    SceneAssetLoader(LoggingProvider& logging,
                     SceneCache* cache,
                     const ComponentSerializerRegistry* serializers);

    [[nodiscard]] AssetStaging LoadStaged(const AssetRecord& record,
                                          const AssetCatalog& catalog) override;

    // Owner-thread commit returning the typed handle (refcount 1, owned by
    // the caller).
    [[nodiscard]] SceneHandle CommitTyped(AssetStaging&& staged);

    // Owner-thread reload: the resident scene at the staged path takes the
    // staged contents in place.
    [[nodiscard]] bool CommitReload(AssetStaging&& staged);

private:
    void WarnOfSchemaChanges(const std::string& path, const SmapContents& contents);

    Logger& Log;
    SceneCache* Cache = nullptr;
    const ComponentSerializerRegistry* Serializers = nullptr;
};
