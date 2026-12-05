#include "WorldCook.h"

#include "CookArtifactTransaction.h"
#include "EditorDocument.h"
#include "WorldDocument.h"

#include <assets/cook/LinkedLightTransport.h>
#include <assets/cook/WorldLinkNavigation.h>
#include <core/json/JsonStringify.h>
#include <core/logging/Logger.h>
#include <core/logging/LoggingProvider.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/transform/TransformComponents.h>
#include <zone/WorldConnectionComponents.h>
#include <zone/WorldLinkValidation.h>
#include <zone/WorldPartitionIds.h>
#include <zone/WorldTopologyCook.h>

#include <algorithm>
#include <fstream>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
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

// Persistent entity ids are the join key for save overlays and cross-scene
// references, so a value shared by two entities — in one zone or across two —
// would silently merge their recorded state. The editor mints uniquely within
// a document; this is the world-wide guard against content duplicated by hand
// (a copied .level file keeps its ids).
bool ValidatePersistentIds(const Registry& registry,
                           std::string_view sceneLabel,
                           std::unordered_map<std::uint64_t, std::string>& seen,
                           std::string* error)
{
    for (EntityId entity : registry.Components.GetAliveEntities())
    {
        const PersistentIdComponent* id =
            registry.Components.TryGet<PersistentIdComponent>(entity);
        if (id == nullptr || !id->Id.IsValid())
            continue;
        // Bit 63 belongs to the runtime allocator; no editor mint sets it, so
        // content carrying one was hand-written and would collide with ids the
        // runtime hands out for dynamically spawned entities.
        if (!IsAuthoredPersistentEntityId(id->Id))
        {
            if (error != nullptr)
                *error = "persistent entity id "
                    + PersistentEntityIdToString(id->Id) + " in '"
                    + std::string(sceneLabel)
                    + "' uses the reserved runtime namespace";
            return false;
        }
        const auto [it, inserted] = seen.emplace(id->Id.Value, std::string(sceneLabel));
        if (!inserted)
        {
            if (error != nullptr)
                *error = "duplicate persistent entity id "
                    + PersistentEntityIdToString(id->Id) + " in '" + it->second
                    + "' and '" + std::string(sceneLabel) + "'";
            return false;
        }
    }
    return true;
}

const LinkEndpoint* FindLinkEndpoint(const ZoneHeader& zone, LinkId link, DockSide side)
{
    for (const LinkEndpoint& endpoint : zone.Links)
        if (endpoint.Id == link && endpoint.Side == side)
            return &endpoint;
    return nullptr;
}

// What one zone offers the zones its links light.
struct ZoneLightSource
{
    std::span<const BakeTriangle> Triangles;
    std::vector<BakeDirectLight> DirectLights;
    std::vector<BakeDirectLight> BounceLights;
};

// One linked halo per direction a spatial link carries, filed under the zone
// holding its destination aperture in endpoint order. Frames come from the
// cooked manifest, the record the runtime reads.
std::vector<std::vector<LinkedBakeHalo>> BuildLinkedBakeHalos(
    const WorldPartitionManifest& cooked, std::span<const ZoneLightSource> sources,
    float probeRayDistance)
{
    std::vector<std::vector<LinkedBakeHalo>> byZone(cooked.Zones.size());
    std::vector<std::vector<std::size_t>> sourceZones(cooked.Zones.size());
    for (std::size_t zoneIndex = 0; zoneIndex < cooked.Zones.size(); ++zoneIndex)
        for (const LinkEndpoint& destination : cooked.Zones[zoneIndex].Links)
        {
            const std::uint32_t direction =
                destination.Side == DockSide::B ? DockDirectionAToB : DockDirectionBToA;
            if (!destination.Aperture.has_value() || (destination.Directions & direction) == 0)
                continue;
            const ZoneHeader* sourceZone = FindZoneHeader(cooked, destination.OtherZone);
            if (sourceZone == nullptr)
                continue;
            const auto sourceIndex = static_cast<std::size_t>(sourceZone - cooked.Zones.data());
            const DockSide sourceSide = destination.Side == DockSide::A ? DockSide::B : DockSide::A;
            const LinkEndpoint* source =
                FindLinkEndpoint(cooked.Zones[sourceIndex], destination.Id, sourceSide);
            if (source == nullptr || !source->Aperture.has_value())
                continue;
            const ZoneLightSource& lit = sources[sourceIndex];
            LinkedBakeHalo halo = BuildLinkedBakeHalo(
                destination.Id, direction, *source->Aperture, *destination.Aperture,
                lit.Triangles, lit.DirectLights, lit.BounceLights, probeRayDistance);
            byZone[zoneIndex].push_back(std::move(halo));
            sourceZones[zoneIndex].push_back(sourceIndex);
        }

    for (std::size_t zoneIndex = 0; zoneIndex < byZone.size(); ++zoneIndex)
        for (std::size_t haloIndex = 0; haloIndex < byZone[zoneIndex].size(); ++haloIndex)
            for (const LinkedBakeHalo& further : byZone[sourceZones[zoneIndex][haloIndex]])
                AddFurtherAperture(byZone[zoneIndex][haloIndex], further.Destination);
    return byZone;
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

    std::vector<fs::path> scenePaths;
    std::vector<std::unique_ptr<EditorDocument>> documents;
    std::vector<ProbeHaloZone> halos;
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
        if (assets != nullptr)
            document->SetAssetEnvironment(*assets);
        if (!document->Load(scenePath.generic_string()))
            return fail("CookWorld: zone '" + zone.Name
                + "': could not load '" + scenePath.generic_string() + "'");
        std::optional<ProbeHaloZone> halo =
            CollectZoneBakeHalo(scenePath, assetsRoot, &logging, assets);
        if (!halo.has_value())
            return fail("CookWorld: zone '" + zone.Name
                + "': could not collect bake halo");
        scenePaths.push_back(scenePath);
        documents.push_back(std::move(document));
        halos.push_back(std::move(*halo));
    }

    // Docks and links are authored as world-scene entities; the cooked manifest
    // carries the topology they compile to, so it is resolved here alongside the
    // rest of the authored input.
    std::vector<AuthoredDockCookInput> dockInputs;
    std::vector<AuthoredLinkCookInput> linkInputs;
    std::string topologyError;
    if (!world.CollectAuthoredTopology(dockInputs, linkInputs, &topologyError))
        return fail("CookWorld: " + topologyError);
    // Every zone is loaded here, so a link is judged against all of them.
    std::vector<AuthoredApertureCookInput> apertureInputs;
    std::vector<ZoneId> zoneIds;
    for (std::size_t zoneIndex = 0; zoneIndex < documents.size(); ++zoneIndex)
    {
        const ZoneId zone = data->Manifest.Zones[zoneIndex].Id;
        zoneIds.push_back(zone);
        WorldDocument::CollectAuthoredApertures(*documents[zoneIndex], zone, apertureInputs);
    }
    for (const ContentRiskRecord& record :
         ValidateAuthoredLinks(data->Manifest, dockInputs, linkInputs, apertureInputs, zoneIds))
    {
        if (record.Severity == ContentRiskSeverity::Error)
            return fail("CookWorld: " + record.RuleId + ": " + record.Message);
        logging.GetLogger<WorldDocument>().Warn("CookWorld: {}: {}", record.RuleId, record.Message);
    }
    const Registry& registry = world.WorldSceneDocument().GetRegistry();
    if (!CookWorldTopology(data->Manifest, dockInputs, linkInputs, apertureInputs, &topologyError))
        return fail("CookWorld: " + topologyError);

    std::vector<ZoneLightSource> lightSources(documents.size());
    for (std::size_t zoneIndex = 0; zoneIndex < documents.size(); ++zoneIndex)
    {
        const World& zoneWorld = documents[zoneIndex]->GetRegistry().Components;
        lightSources[zoneIndex] = ZoneLightSource{
            .Triangles = halos[zoneIndex].Triangles,
            .DirectLights = CollectBakeLights(zoneWorld, false),
            .BounceLights = CollectBakeLights(zoneWorld, true),
        };
    }
    const std::vector<std::vector<LinkedBakeHalo>> linkedHalos = BuildLinkedBakeHalos(
        data->Manifest, lightSources, lightmapParams.Probe.MaxRayDistance);
    lightSources.clear();
    for (const std::vector<LinkedBakeHalo>& zoneHalos : linkedHalos)
        data->LinkedHaloCount += zoneHalos.size();
    std::vector<std::vector<NavLinkRecord>> linkNavigation;
    for (const ZoneHeader& zone : data->Manifest.Zones)
        linkNavigation.push_back(WorldLinkNavLinks(zone));

    for (std::size_t zoneIndex = 0;
         zoneIndex < data->Manifest.Zones.size(); ++zoneIndex)
    {
        std::swap(halos[zoneIndex], halos.back());
        const std::span<const ProbeHaloZone> neighbors(
            halos.data(), halos.size() - 1);
        std::error_code ec;
        const std::string sourceRel =
            fs::relative(scenePaths[zoneIndex], assetsRoot, ec).generic_string();
        std::string inputError;
        DocumentCookOptions documentOptions = options;
        documentOptions.OutputNamespace = "_world-generations/"
            + data->WorldStem + "/"
            + ZoneIdToString(data->Manifest.Zones[zoneIndex].Id);
        std::optional<DocumentCookInput> input = CollectDocumentCookInput(
            *documents[zoneIndex], assetsRoot, cellSize, logging, assets,
            lightmapParams,
            WorldCookZoneInput{ .Zones = neighbors, .Links = linkedHalos[zoneIndex],
                                .NavLinks = linkNavigation[zoneIndex] },
            documentOptions, &inputError);
        std::swap(halos[zoneIndex], halos.back());
        if (!input.has_value())
            return fail("CookWorld: zone '" + data->Manifest.Zones[zoneIndex].Name
                + "': " + inputError);
        data->Documents.push_back(WorldCookInput::Data::Document{
            .ZoneIndex = zoneIndex,
            .Label = data->Manifest.Zones[zoneIndex].Name,
            .LevelName = scenePaths[zoneIndex].stem().generic_string(),
            .SourceRel = sourceRel,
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
        document.SetContentRoots({ assetsRoot });
        if (assets != nullptr)
            document.SetAssetEnvironment(*assets);
        if (!document.Load(scenePath.generic_string()))
            return fail("CookWorld: could not load world scene '"
                + scenePath.generic_string() + "'");
        if (!document.GetPresentation().IsEmpty())
            logging.GetLogger<WorldDocument>().Warn(
                "CookWorld: world scene '{}' sets presentation settings, which a world scene does not "
                "carry; set them on the world instead", data->Manifest.WorldSceneRef);
        std::string inputError;
        DocumentCookOptions documentOptions = options;
        documentOptions.OutputNamespace =
            "_world-generations/" + data->WorldStem + "/world_scene";
        std::optional<DocumentCookInput> input = CollectDocumentCookInput(
            document, assetsRoot, cellSize, logging, assets, lightmapParams,
            {}, documentOptions, &inputError);
        if (!input.has_value())
            return fail("CookWorld: world scene: " + inputError);
        data->Documents.push_back(WorldCookInput::Data::Document{
            .Label = "world scene",
            .LevelName = scenePath.stem().generic_string(),
            .SourceRel = fs::relative(scenePath, assetsRoot, ec).generic_string(),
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
    if (!ValidateGateBindings(registry, authoredDocks, "world scene",
                              &worldBindingError))
        return fail("CookWorld: " + worldBindingError);

    std::unordered_map<std::uint64_t, std::string> seenPersistentIds;
    for (std::size_t zoneIndex = 0; zoneIndex < documents.size(); ++zoneIndex)
    {
        std::string identityError;
        if (!ValidatePersistentIds(documents[zoneIndex]->GetRegistry(),
                                   data->Manifest.Zones[zoneIndex].Name,
                                   seenPersistentIds, &identityError))
            return fail("CookWorld: " + identityError);
    }
    std::string worldIdentityError;
    if (!ValidatePersistentIds(registry, "world scene", seenPersistentIds,
                               &worldIdentityError))
        return fail("CookWorld: " + worldIdentityError);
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
        const std::string sceneRef = fs::relative(
            cookedDocument.CookedScenePath, assetsRoot, ec).generic_string();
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

    const fs::path manifestPath = assetsRoot / ".cooked/worlds"
        / (input.Input->WorldStem + ".sworld.json");
    CookArtifactTransaction publication(assetsRoot,
        "worlds/" + input.Input->WorldStem);
    std::ofstream file(publication.Stage(manifestPath),
                       std::ios::binary | std::ios::trunc);
    if (!file.is_open())
    {
        result.Error = "CookWorld: cannot stage '" + manifestPath.generic_string() + "'";
        return result;
    }
    file << JsonStringify(WriteWorldPartitionManifest(cooked), true);
    file.close();
    if (!file.good())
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
