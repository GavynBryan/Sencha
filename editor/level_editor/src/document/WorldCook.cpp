#include "WorldCook.h"

#include "CookArtifactTransaction.h"
#include "CookSourceFiles.h"
#include "DocumentPublication.h"
#include "EditorDocument.h"
#include "LinkCook.h"
#include "NavigationCookInput.h"
#include "PublishedCook.h"
#include "WorldDocument.h"

#include "scene_source/SceneSourcePaths.h"

#include <assets/cook/ContentManifestCook.h>
#include <assets/cook/CookedCache.h>
#include <assets/cook/LinkedLightTransport.h>
#include <core/assets/AssetPath.h>
#include <core/hash/ContentHash.h>
#include <core/io/FileBytes.h>
#include <core/logging/Logger.h>
#include <core/logging/LoggingProvider.h>
#include <world/transform/TransformComponents.h>
#include <zone/CookedWorldFile.h>
#include <zone/WorldConnectionComponents.h>
#include <zone/WorldPartitionIds.h>
#include <zone/WorldTopologyCook.h>

#include <algorithm>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace
{

// A gate binding names a dock the cook must have compiled; a binding left
// behind by a deleted dock would cook into content nothing can open.
bool ValidateGateBindings(const Registry& registry,
                          const std::vector<DockId>& docks,
                          std::string_view sceneLabel,
                          std::string* error)
{
    for (EntityId entity : registry.Components.GetAliveEntities())
    {
        const DockGateBinding* binding =
            registry.Components.TryGet<DockGateBinding>(entity);
        if (binding == nullptr)
            continue;
        if (binding->Id.IsValid()
            && std::find(docks.begin(), docks.end(), binding->Id) != docks.end())
        {
            continue;
        }
        if (error != nullptr)
            *error = "gate binding in '" + std::string(sceneLabel)
                + "' references missing dock " + DockIdToString(binding->Id);
        return false;
    }
    return true;
}

// A route and a sound's way are looked for within a zone, and a world scene is in none
// (docs/navigation/runtime.md, docs/audio/acoustic-bake.md).
CookProfile WithoutWhatOnlyAZoneUses(CookProfile profile)
{
    for (const std::string_view family : { CookOutputFamilies::Navigation, CookOutputFamilies::Acoustics })
    {
        std::erase_if(profile.OutputPolicies, [&](const CookOutputPolicy& policy) { return policy.Family == family; });
        profile.OutputPolicies.push_back({ std::string(family), CookOutputDisposition::Withdraw });
    }
    return profile;
}

void WarnOfWhatAWorldSceneCannotCarry(const EditorDocument& scene, std::string_view sceneRef, Logger& log)
{
    if (!scene.GetPresentation().IsEmpty())
        log.Warn("CookWorld: world scene '{}' sets presentation settings, which a world scene does not "
                 "carry; set them on the world instead", sceneRef);
    if (!CollectNavLinks(scene).empty())
        log.Warn("CookWorld: world scene '{}' has navigation links, which no route can use from there; "
                 "put each in the zone it stands in", sceneRef);
}

std::vector<std::filesystem::path> ContentRootsOf(const WorldDocument& world, const std::filesystem::path& assetsRoot)
{
    return world.ContentRoots().empty() ? std::vector{ assetsRoot } : world.ContentRoots();
}

// Records that `published` is the .swmap of the world at `sourceRel`, so it goes when that source does. No other world
// can still say so. One authored outside the content has no such name, and stays.
bool StageWorldEntry(const std::filesystem::path& assetsRoot, const std::string& sourceRel, AssetId sourceId,
                     const std::filesystem::path& published, std::uint64_t contentHash,
                     CookArtifactTransaction& publication)
{
    const std::filesystem::path cooked = ResolveContentRoot(assetsRoot).Cooked;
    const std::filesystem::path indexFile = cooked / kCookedCacheIndexFileName;
    const std::string name = published.lexically_relative(cooked).generic_string();
    const std::string target = std::filesystem::path(name).replace_extension().generic_string();
    CookedCacheIndex index;
    (void)CookedCacheIndex::LoadFromFile(indexFile.generic_string(), index); // cold cache is fine
    std::vector<CookedEntryKey> replaced;
    for (const auto& [key, entry] : index.Entries())
        if (key.Target == target)
            replaced.push_back(key);
    for (const CookedEntryKey& key : replaced)
        index.Erase(key);
    if (!sourceRel.empty())
        index.Put({ .SourceRelPath = sourceRel,
                    .Target = target,
                    .InputFingerprint = contentHash,
                    .Artifacts = { { .Path = AssetPathOf(name),
                                     .FileRelPath = published.lexically_relative(assetsRoot).generic_string(),
                                     .Type = AssetType::World,
                                     .ContentHash = contentHash } },
                    .SourceId = sourceId });
    return StageCookedIndex(index, indexFile, publication);
}

} // namespace

struct WorldCookInput::Data
{
    struct Document
    {
        std::size_t ZoneIndex = static_cast<std::size_t>(-1);
        std::string Label;
        std::string LevelName;
        std::string SourceRel;
        DocumentCookInput Input;
    };

    WorldPartitionManifest Manifest;
    std::string WorldStem;
    std::string SourceRel;
    std::vector<Document> Documents;
    std::size_t LinkedHaloCount = 0;
};

WorldCookInput::WorldCookInput(std::unique_ptr<Data> data)
    : Input(std::move(data))
{
}

WorldCookInput::WorldCookInput(WorldCookInput&&) noexcept = default;
WorldCookInput& WorldCookInput::operator=(WorldCookInput&&) noexcept = default;
WorldCookInput::~WorldCookInput() = default;

std::optional<WorldCookInput> CollectWorldCookInput(
    WorldDocument& world,
    const std::filesystem::path& assetsRoot,
    double cellSize,
    LoggingProvider& logging,
    RuntimeAssets* assets,
    const LightingCookParams& lightmapParams,
    const DocumentCookOptions& options,
    std::string* error)
{
    namespace fs = std::filesystem;
    const auto fail = [error](std::string message) -> std::optional<WorldCookInput>
    {
        if (error != nullptr)
            *error = std::move(message);
        return std::nullopt;
    };

    if (!world.IsWorld())
        return fail("CookWorld: no world is open");
    if (!world.Manifest().Transitions.empty())
        return fail("CookWorld: unresolved legacy transitions must be migrated or discarded");

    std::string blocked;
    world.VisitOpenZones([&](ZoneId, EditorDocument& document, const ZoneViewState&)
    {
        if (!document.IsDirty())
            return;
        if (!blocked.empty())
            blocked += ", ";
        blocked += document.GetDisplayName();
    });
    if (world.WorldSceneDocument().IsDirty())
    {
        if (!blocked.empty())
            blocked += ", ";
        blocked += "world scene";
    }
    if (!blocked.empty())
        return fail("CookWorld: unsaved zone documents: " + blocked);

    world.Revalidate();
    for (const ContentRiskRecord& record : world.ValidationRecords())
    {
        if (record.Severity != ContentRiskSeverity::Error)
            continue;
        return fail("CookWorld: validation failed: " + record.RuleId + ": "
            + record.Message);
    }

    auto data = std::make_unique<WorldCookInput::Data>();
    data->Manifest = world.Manifest();
    data->WorldStem = fs::path(std::string(world.WorldPath())).stem().string();

    const std::vector<fs::path> contentRoots = ContentRootsOf(world, assetsRoot);
    data->SourceRel = ContentRelativePath(MakeSceneSourcePath(contentRoots, fs::path(std::string(world.WorldPath()))));
    std::vector<fs::path> scenePaths;
    std::vector<std::unique_ptr<EditorDocument>> documents;
    std::vector<ProbeHaloZone> halos;
    CookSourceFiles files(assetsRoot, logging);
    scenePaths.reserve(data->Manifest.Zones.size());
    documents.reserve(data->Manifest.Zones.size());
    halos.reserve(data->Manifest.Zones.size());
    for (const ZoneHeader& zone : data->Manifest.Zones)
    {
        if (zone.Id == kSceneLevelZone || zone.Id == kWorldSceneZone)
            return fail("CookWorld: zone '" + zone.Name + "' has the id "
                + ZoneIdToString(zone.Id) + ", which is reserved");
        const fs::path scenePath = world.ResolveScenePath(zone.SceneRef);
        std::error_code ec;
        if (zone.SceneRef.empty() || !fs::exists(scenePath, ec))
            return fail("CookWorld: zone '" + zone.Name
                + "' has no saved scene; save the world first");

        auto document = std::make_unique<EditorDocument>(logging);
        if (std::string loadError; !LoadDocumentForCook(*document, scenePath, contentRoots, assets, &loadError))
            return fail("CookWorld: zone '" + zone.Name
                + "': could not load '" + scenePath.generic_string() + "': " + loadError);
        halos.push_back(CollectBakeHalo(*document, files, assets));
        scenePaths.push_back(scenePath);
        documents.push_back(std::move(document));
    }

    // Docks and links are authored as world-scene entities; the cooked manifest
    // carries the topology they compile to.
    std::vector<AuthoredDockCookInput> dockInputs;
    std::vector<AuthoredLinkCookInput> linkInputs;
    std::string topologyError;
    if (!world.CollectAuthoredTopology(dockInputs, linkInputs, &topologyError))
        return fail("CookWorld: " + topologyError);
    std::vector<LinkCookZone> linkZones;
    for (std::size_t zoneIndex = 0; zoneIndex < documents.size(); ++zoneIndex)
        linkZones.push_back({ .Document = documents[zoneIndex].get(), .Occluders = [&halos, zoneIndex] {
                                 return std::span<const Triangle3d>(halos[zoneIndex].Triangles);
                             } });
    std::optional<CookedLinks> links = CookAuthoredLinks(
        data->Manifest, world.WorldSceneDocument(), dockInputs, linkInputs, linkZones,
        lightmapParams.Probe.MaxRayDistance, logging, &topologyError);
    if (!links.has_value())
        return fail("CookWorld: " + topologyError);
    data->Manifest = std::move(links->Manifest);
    for (const std::vector<LinkedBakeHalo>& zoneHalos : links->Halos)
        data->LinkedHaloCount += zoneHalos.size();

    const std::string generations = std::string(kWorldGenerationsFolder) + "/" + data->WorldStem + "/";
    for (std::size_t zoneIndex = 0;
         zoneIndex < data->Manifest.Zones.size(); ++zoneIndex)
    {
        std::swap(halos[zoneIndex], halos.back());
        const std::span<const ProbeHaloZone> neighbors(
            halos.data(), halos.size() - 1);
        const std::string levelName = scenePaths[zoneIndex].stem().generic_string();
        std::string inputError;
        DocumentCookOptions documentOptions = options;
        documentOptions.OutputNamespace = generations
            + ZoneIdToString(data->Manifest.Zones[zoneIndex].Id);
        std::optional<DocumentCookInput> input = CollectDocumentCookInput(
            *documents[zoneIndex], files, cellSize, logging, assets,
            lightmapParams,
            WorldCookZoneInput{ .Zones = neighbors, .Links = links->Halos[zoneIndex],
                                .NavLinks = links->NavLinks[zoneIndex] },
            documentOptions, &inputError);
        std::swap(halos[zoneIndex], halos.back());
        if (!input.has_value())
            return fail("CookWorld: zone '" + data->Manifest.Zones[zoneIndex].Name
                + "': " + inputError);
        data->Documents.push_back(WorldCookInput::Data::Document{
            .ZoneIndex = zoneIndex,
            .Label = data->Manifest.Zones[zoneIndex].Name,
            .LevelName = levelName,
            .SourceRel = DocumentCookSource(*documents[zoneIndex], levelName),
            .Input = std::move(*input),
        });
    }

    if (!data->Manifest.WorldSceneRef.empty())
    {
        const fs::path scenePath = world.ResolveScenePath(data->Manifest.WorldSceneRef);
        std::error_code ec;
        if (!fs::exists(scenePath, ec))
            return fail("CookWorld: world scene '" + data->Manifest.WorldSceneRef
                + "' has no saved file; save the world first");
        EditorDocument document(logging);
        if (std::string loadError; !LoadDocumentForCook(document, scenePath, contentRoots, assets, &loadError))
            return fail("CookWorld: could not load world scene '"
                + scenePath.generic_string() + "': " + loadError);
        WarnOfWhatAWorldSceneCannotCarry(document, data->Manifest.WorldSceneRef, logging.GetLogger<WorldDocument>());
        std::string inputError;
        DocumentCookOptions documentOptions = options;
        const CookProfile profile = WithoutWhatOnlyAZoneUses(SelectedCookProfile(options));
        documentOptions.Profile = &profile;
        documentOptions.OutputNamespace = generations + "world_scene";
        std::optional<DocumentCookInput> input = CollectDocumentCookInput(
            document, files, cellSize, logging, assets, lightmapParams,
            {}, documentOptions, &inputError);
        if (!input.has_value())
            return fail("CookWorld: world scene: " + inputError);
        data->Documents.push_back(WorldCookInput::Data::Document{
            .Label = "world scene",
            .LevelName = scenePath.stem().generic_string(),
            .SourceRel = DocumentCookSource(document, scenePath.stem().generic_string()),
            .Input = std::move(*input),
        });
    }

    std::vector<DockId> authoredDocks;
    authoredDocks.reserve(dockInputs.size());
    for (const AuthoredDockCookInput& dockInput : dockInputs)
        authoredDocks.push_back(dockInput.Dock.Id);
    for (std::size_t zoneIndex = 0; zoneIndex < documents.size(); ++zoneIndex)
    {
        std::string bindingError;
        if (!ValidateGateBindings(documents[zoneIndex]->GetRegistry(), authoredDocks,
                                  data->Manifest.Zones[zoneIndex].Name, &bindingError))
            return fail("CookWorld: " + bindingError);
    }
    std::string worldBindingError;
    if (!ValidateGateBindings(world.WorldSceneDocument().GetRegistry(), authoredDocks, "world scene",
                              &worldBindingError))
        return fail("CookWorld: " + worldBindingError);
    return WorldCookInput(std::move(data));
}

WorldCookResult ExecuteWorldCook(WorldCookInput input,
                                 const std::filesystem::path& assetsRoot,
                                 LoggingProvider& logging)
{
    namespace fs = std::filesystem;
    WorldCookResult result;
    if (input.Input == nullptr)
    {
        result.Error = "CookWorld: empty cook input";
        return result;
    }

    WorldPartitionManifest& cooked = input.Input->Manifest;
    for (WorldCookInput::Data::Document& document : input.Input->Documents)
    {
        DocumentCookResult cookedDocument = ExecuteDocumentCook(
            std::move(document.Input), document.LevelName, document.SourceRel,
            assetsRoot, logging);
        if (!cookedDocument.Success)
        {
            result.Error = "CookWorld: " + document.Label + ": "
                + cookedDocument.Error;
            return result;
        }

        if (cookedDocument.LinkedHaloCount > 0)
        {
            const LinkedTransportCounters& direct = cookedDocument.LinkedDirect;
            const LinkedTransportCounters& probes = cookedDocument.LinkedProbes;
            logging.GetLogger<WorldDocument>().Info(
                "cooked '{}' through {} linked halos: {} of {} lightmap paths evaluated, {} lit; "
                "{} probe rays reached an aperture, {} crossed, {} stopped at a second",
                document.Label, cookedDocument.LinkedHaloCount, direct.PathsEvaluated,
                direct.PathCandidates, direct.PathsLit, probes.ProbeRaysReaching,
                probes.ProbeRaysCrossing, probes.ProbeRaysStopped);
        }

        std::error_code ec;
        const AssetRef sceneRef{
            .Type = AssetType::Scene,
            .Path = AssetPathOf(fs::relative(cookedDocument.CookedScenePath,
                                             ResolveContentRoot(assetsRoot).Cooked, ec).generic_string()),
        };
        if (document.ZoneIndex != static_cast<std::size_t>(-1))
        {
            ZoneHeader& zone = cooked.Zones[document.ZoneIndex];
            zone.CookedSceneRef = sceneRef;
            zone.CookedContentHash = cookedDocument.ContentHash;
        }
        else
        {
            cooked.CookedWorldSceneRef = sceneRef;
            cooked.CookedWorldContentHash = cookedDocument.ContentHash;
        }
    }

    const fs::path manifestPath = CookedWorldPath(assetsRoot, input.Input->WorldStem);
    CookArtifactTransaction publication(assetsRoot,
        "worlds/" + input.Input->WorldStem);
    const std::vector<std::byte> encoded = EncodeCookedWorld(cooked);
    if (!StageWorldEntry(assetsRoot, input.Input->SourceRel, cooked.Id, manifestPath, HashBytes64(encoded), publication)
        || !WriteFileBytes(publication.Stage(manifestPath), encoded))
    {
        result.Error = "CookWorld: write failed for '" + manifestPath.generic_string() + "'";
        return result;
    }
    std::string publishError;
    if (!publication.Commit(&publishError))
    {
        result.Error = "CookWorld: " + publishError;
        return result;
    }
    if (!RefreshContentManifest(assetsRoot, logging.GetLogger<WorldDocument>()))
    {
        result.Error = "CookWorld: the content manifest could not be written";
        return result;
    }

    logging.GetLogger<WorldDocument>().Info(
        "cooked world '{}': {} zones -> {}", cooked.Name, cooked.Zones.size(),
        manifestPath.generic_string());
    result.Success = true;
    result.CookedManifestPath = manifestPath;
    result.ZoneCount = cooked.Zones.size();
    result.LinkedHaloCount = input.Input->LinkedHaloCount;
    return result;
}

WorldCookResult CookWorld(WorldDocument& world,
                          const std::filesystem::path& assetsRoot,
                          double cellSize,
                          LoggingProvider& logging,
                          RuntimeAssets* assets,
                          const LightingCookParams& lightmapParams,
                          const DocumentCookOptions& options)
{
    std::string error;
    std::optional<WorldCookInput> input = CollectWorldCookInput(
        world, assetsRoot, cellSize, logging, assets, lightmapParams, options,
        &error);
    if (!input.has_value())
    {
        WorldCookResult result;
        result.Error = std::move(error);
        return result;
    }
    return ExecuteWorldCook(std::move(*input), assetsRoot, logging);
}
