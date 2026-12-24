#include "document/LinkCook.h"

#include "document/CookSourceFiles.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/LinkArrival.h"
#include "document/LinkAuthoring.h"

#include <assets/cook/WorldLinkNavigation.h>
#include <core/logging/Logger.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/Query.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/transform/TransformComponents.h>
#include <zone/WorldConnectionComponents.h>
#include <zone/WorldLinkValidation.h>
#include <zone/ZoneId.h>

#include <algorithm>
#include <cassert>
#include <filesystem>
#include <format>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace
{

// Cost follows the entities holding `Component`, not the document's entity count.
// Sorted, so the order does not follow archetype layout.
template <typename Component>
std::vector<EntityId> EntitiesHolding(const EditorDocument& document)
{
    std::vector<EntityId> held;
    const World& components = document.GetRegistry().Components;
    if (!components.IsRegistered<Component>())
        return held;
    Query<With<Component>> holders(components);
    holders.ForEachChunk([&](auto& view) {
        for (std::uint32_t row = 0; row < view.Count(); ++row)
            held.push_back(view.Entity(row));
    });
    std::ranges::sort(held);
    return held;
}

// Persistent ids join save overlays, cross-scene references and link ends, so
// one shared by two entities would merge them. The editor mints uniquely; this
// guards content duplicated by hand (a copied file keeps its ids).
bool ValidatePersistentIds(const Registry& registry, std::string_view sceneLabel,
                           std::unordered_map<std::uint64_t, std::string>& seen, std::string* error)
{
    for (EntityId entity : registry.Components.GetAliveEntities())
    {
        const PersistentIdComponent* id = registry.Components.TryGet<PersistentIdComponent>(entity);
        if (id == nullptr || !id->Id.IsValid())
            continue;
        // Bit 63 belongs to the runtime allocator, so no editor mint sets it.
        if (!IsAuthoredPersistentEntityId(id->Id))
        {
            if (error != nullptr)
                *error = "persistent entity id " + PersistentEntityIdToString(id->Id) + " in '"
                    + std::string(sceneLabel) + "' uses the reserved runtime namespace";
            return false;
        }
        const auto [it, inserted] = seen.emplace(id->Id.Value, std::string(sceneLabel));
        if (!inserted)
        {
            if (error != nullptr)
                *error = "duplicate persistent entity id " + PersistentEntityIdToString(id->Id) + " in '"
                    + it->second + "' and '" + std::string(sceneLabel) + "'";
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
    std::span<const Triangle3d> Triangles;
    std::vector<BakeDirectLight> DirectLights;
    std::vector<BakeDirectLight> BounceLights;
};

bool CarriesLight(const WorldPartitionManifest& cooked)
{
    return std::ranges::any_of(cooked.Zones, [](const ZoneHeader& zone) {
        return std::ranges::any_of(zone.Links, [](const LinkEndpoint& end) { return end.Aperture.has_value(); });
    });
}

// One linked halo per direction a spatial link carries, filed under the zone
// holding its destination aperture in endpoint order. Frames come from the
// cooked manifest, the record the runtime reads.
std::vector<std::vector<LinkedBakeHalo>> BuildLinkedBakeHalos(const WorldPartitionManifest& cooked,
                                                              std::span<const ZoneLightSource> sources,
                                                              float probeRayDistance)
{
    std::vector<std::vector<LinkedBakeHalo>> byZone(cooked.Zones.size());
    std::vector<std::vector<std::size_t>> sourceZones(cooked.Zones.size());
    for (std::size_t zoneIndex = 0; zoneIndex < cooked.Zones.size(); ++zoneIndex)
        for (const LinkEndpoint& destination : cooked.Zones[zoneIndex].Links)
        {
            const std::uint32_t direction = destination.Side == DockSide::B ? DockDirectionAToB : DockDirectionBToA;
            if (!destination.Aperture.has_value() || (destination.Directions & direction) == 0)
                continue;
            const ZoneHeader* sourceZone = FindZoneHeader(cooked, destination.OtherZone);
            if (sourceZone == nullptr)
                continue;
            const auto sourceIndex = static_cast<std::size_t>(sourceZone - cooked.Zones.data());
            const DockSide sourceSide = destination.Side == DockSide::A ? DockSide::B : DockSide::A;
            const LinkEndpoint* source = FindLinkEndpoint(cooked.Zones[sourceIndex], destination.Id, sourceSide);
            if (source == nullptr || !source->Aperture.has_value())
                continue;
            const ZoneLightSource& lit = sources[sourceIndex];
            byZone[zoneIndex].push_back(BuildLinkedBakeHalo(destination.Id, direction, *source->Aperture,
                                                            *destination.Aperture, lit.Triangles, lit.DirectLights,
                                                            lit.BounceLights, probeRayDistance));
            sourceZones[zoneIndex].push_back(sourceIndex);
        }

    for (std::size_t zoneIndex = 0; zoneIndex < byZone.size(); ++zoneIndex)
        for (std::size_t haloIndex = 0; haloIndex < byZone[zoneIndex].size(); ++haloIndex)
            for (const LinkedBakeHalo& further : byZone[sourceZones[zoneIndex][haloIndex]])
                AddFurtherAperture(byZone[zoneIndex][haloIndex], further.Destination);
    return byZone;
}

// Whoever stands round an end that lies in a floor falls into it, and may come out standing on a wall.
void WarnOfLinkEndsThatTiltWhoFallsIn(const WorldLink& link, const LinkEndFrames& ends,
                                      std::vector<ContentRiskRecord>& records)
{
    for (const DockSide fallenInto : { DockSide::A, DockSide::B })
    {
        const std::optional<ExpectedArrival> arrival =
            ExpectedArrivalAt(link, ends, OtherSide(fallenInto), kDefaultCharacter);
        const bool liesInAFloor = ApertureFacesUp(ends.At(fallenInto), Vec3d::Up());
        const bool takesThemOffTheFloor = arrival && arrival->Ground != StandsOn::Floor;
        if (liesInAFloor && takesThemOffTheFloor)
            records.push_back({
                .Severity = ContentRiskSeverity::Warning,
                .Kind = ContentRiskSourceKind::Link,
                .SourceId = link.Id.Value,
                .RuleId = std::string(LinkRule::ArrivesTilted),
                .Message = std::format("link {} goes both ways and turns gravity with the doorway, and end {} lies in "
                                       "a floor: somebody on that floor falls in and comes out standing on {}. Give "
                                       "the link one direction where that is not wanted",
                                       LinkIdToString(link.Id), LetterOfLinkEnd(fallenInto),
                                       WordsForGround(arrival->Ground)),
            });
    }
}

} // namespace

std::vector<ContentRiskRecord> JudgeAuthoredLinks(const WorldPartitionManifest& manifest,
                                                  std::span<const AuthoredDockCookInput> docks,
                                                  std::span<const AuthoredLinkCookInput> links,
                                                  std::span<const AuthoredApertureCookInput> apertures,
                                                  std::span<const ZoneId> collectedZones)
{
    std::vector<ContentRiskRecord> records =
        ValidateAuthoredLinks(manifest, docks, links, apertures, collectedZones, kDefaultCharacter.Height);
    const std::set<std::uint64_t> refused = RefusedLinks(records);
    std::vector<const WorldLink*> openBothWays;
    for (const AuthoredLinkCookInput& input : links)
        if (input.Link.Directions == DockDirectionBoth && !refused.contains(input.Link.Id.Value))
            openBothWays.push_back(&input.Link);
    std::ranges::stable_sort(openBothWays, {}, [](const WorldLink* link) { return link->Id.Value; });
    for (const WorldLink* link : openBothWays)
    {
        const std::optional<ApertureFrame> a = AuthoredApertureFrame(apertures, link->EndpointA.Target);
        const std::optional<ApertureFrame> b = AuthoredApertureFrame(apertures, link->EndpointB.Target);
        if (a && b)
            WarnOfLinkEndsThatTiltWhoFallsIn(*link, { *a, *b }, records);
    }
    return records;
}

std::optional<CookedLinks> CookAuthoredLinks(WorldPartitionManifest manifest,
                                             const EditorDocument& linkHost,
                                             std::span<const AuthoredDockCookInput> docks,
                                             std::span<const AuthoredLinkCookInput> links,
                                             std::span<const LinkCookZone> zones,
                                             float probeRayDistance,
                                             LoggingProvider& logging,
                                             std::string* error)
{
    assert(zones.size() == manifest.Zones.size());
    const auto fail = [error](std::string message) -> std::optional<CookedLinks> {
        if (error != nullptr)
            *error = std::move(message);
        return std::nullopt;
    };

    for (const AuthoredLinkCookInput& input : links)
        if (const std::optional<ContentRiskRecord> refused = LinkRefusedByManifest(manifest, input.Link))
            return fail(refused->RuleId + ": " + refused->Message);

    std::unordered_map<std::uint64_t, std::string> seenIds;
    std::string identityError;
    bool hostIsZone = false;
    std::vector<ContentRiskRecord> stray;
    for (std::size_t zoneIndex = 0; zoneIndex < zones.size(); ++zoneIndex)
    {
        const EditorDocument& document = *zones[zoneIndex].Document;
        const ZoneHeader& zone = manifest.Zones[zoneIndex];
        if (!ValidatePersistentIds(document.GetRegistry(), zone.Name, seenIds, &identityError))
            return fail(identityError);
        if (&document == &linkHost)
            hostIsZone = true;
        else
            ReportLinksOutsideHost(document, zone.Id, manifest, stray);
    }
    if (!hostIsZone && !ValidatePersistentIds(linkHost.GetRegistry(), "world scene", seenIds, &identityError))
        return fail(identityError);
    if (!stray.empty())
        return fail(stray.front().RuleId + ": " + stray.front().Message);

    std::vector<AuthoredApertureCookInput> apertures;
    std::vector<ZoneId> zoneIds;
    for (std::size_t zoneIndex = 0; zoneIndex < zones.size(); ++zoneIndex)
    {
        zoneIds.push_back(manifest.Zones[zoneIndex].Id);
        CollectAuthoredApertures(*zones[zoneIndex].Document, zoneIds.back(), apertures);
    }
    for (const ContentRiskRecord& record : JudgeAuthoredLinks(manifest, docks, links, apertures, zoneIds))
    {
        if (record.Severity == ContentRiskSeverity::Error)
            return fail(record.RuleId + ": " + record.Message);
        logging.GetLogger("LinkCook").Warn("{}: {}", record.RuleId, record.Message);
    }
    std::string topologyError;
    if (!CookWorldTopology(manifest, docks, links, apertures, &topologyError))
        return fail(topologyError);

    CookedLinks cooked{ .Manifest = std::move(manifest), .Halos = {}, .NavLinks = {} };
    for (const ZoneHeader& zone : cooked.Manifest.Zones)
        cooked.NavLinks.push_back(WorldLinkNavLinks(zone));
    if (!CarriesLight(cooked.Manifest))
    {
        cooked.Halos.resize(zones.size());
        return cooked;
    }
    std::vector<ZoneLightSource> sources;
    for (const LinkCookZone& zone : zones)
    {
        sources.push_back({ .Triangles = zone.Occluders(),
                            .DirectLights = CollectBakeLights(*zone.Document, false),
                            .BounceLights = CollectBakeLights(*zone.Document, true) });
    }
    cooked.Halos = BuildLinkedBakeHalos(cooked.Manifest, sources, probeRayDistance);
    return cooked;
}

std::vector<EntityId> LinkEntitiesOf(const EditorDocument& document)
{
    return EntitiesHolding<WorldLink>(document);
}

bool HoldsLink(const EditorDocument& document)
{
    return !LinkEntitiesOf(document).empty();
}

bool CollectAuthoredTopology(const EditorDocument& linkHost, std::vector<AuthoredDockCookInput>& docks,
                             std::vector<AuthoredLinkCookInput>& links, std::string* error)
{
    const Registry& registry = linkHost.GetRegistry();
    const auto authoredEntityOf = [](EntityId entity) {
        return (static_cast<std::uint64_t>(entity.Generation) << 32) | entity.Index;
    };
    for (EntityId entity : EntitiesHolding<WorldDock>(linkHost))
    {
        const LocalTransform* transform = registry.Components.TryGet<LocalTransform>(entity);
        if (transform == nullptr)
        {
            if (error != nullptr)
                *error = "a world dock has no transform";
            return false;
        }
        docks.push_back({ *registry.Components.TryGet<WorldDock>(entity), transform->Value, authoredEntityOf(entity) });
    }
    for (EntityId entity : LinkEntitiesOf(linkHost))
        links.push_back({ *registry.Components.TryGet<WorldLink>(entity), authoredEntityOf(entity) });
    return true;
}

void CollectAuthoredApertures(const EditorDocument& zoneDocument, ZoneId zone,
                              std::vector<AuthoredApertureCookInput>& apertures)
{
    const EditorScene& scene = zoneDocument.GetScene();
    const Registry& registry = zoneDocument.GetRegistry();
    for (EntityId entity : EntitiesHolding<LinkAperture>(zoneDocument))
    {
        const PersistentIdComponent* id = registry.Components.TryGet<PersistentIdComponent>(entity);
        const Transform3f* transform = scene.TryGetWorldTransform(entity);
        if (id == nullptr || !id->Id.IsValid() || transform == nullptr)
            continue;
        apertures.push_back({ .Id = id->Id,
                              .Zone = zone,
                              .Aperture = *registry.Components.TryGet<LinkAperture>(entity),
                              .Transform = *transform });
    }
}

void ReportLinksOutsideHost(const EditorDocument& zoneDocument, ZoneId zone, const WorldPartitionManifest& manifest,
                            std::vector<ContentRiskRecord>& records)
{
    const Registry& registry = zoneDocument.GetRegistry();
    for (EntityId entity : LinkEntitiesOf(zoneDocument))
    {
        const WorldLink& link = *registry.Components.TryGet<WorldLink>(entity);
        records.push_back({
            .Severity = ContentRiskSeverity::Error,
            .Kind = ContentRiskSourceKind::Link,
            .SourceId = link.Id.Value,
            .RuleId = std::string(LinkRule::OutsideWorldScene),
            .Message = std::format("link {} is in zone {}; a world's links belong in its world scene",
                                   LinkIdToString(link.Id), ZoneDisplayName(manifest, zone)),
        });
    }
}

std::set<std::uint64_t> RefusedLinks(std::span<const ContentRiskRecord> records)
{
    std::set<std::uint64_t> refused;
    for (const ContentRiskRecord& record : records)
        if (record.Severity == ContentRiskSeverity::Error && record.Kind == ContentRiskSourceKind::Link)
            refused.insert(record.SourceId);
    return refused;
}

bool HoldsOneZone(const WorldPartitionManifest& manifest)
{
    return manifest.Zones.size() == 1;
}

std::optional<ContentRiskRecord> LinkRefusedByManifest(const WorldPartitionManifest& manifest, const WorldLink& link)
{
    const auto refuse = [&](std::string_view rule, std::string message) {
        return ContentRiskRecord{ .Severity = ContentRiskSeverity::Error,
                                  .Kind = ContentRiskSourceKind::Link,
                                  .SourceId = link.Id.Value,
                                  .RuleId = std::string(rule),
                                  .Message = std::move(message) };
    };
    const std::string name = LinkIdToString(link.Id);
    if (!link.EndpointA.Target.IsValid() && !link.EndpointB.Target.IsValid() && HoldsOneZone(manifest))
        return refuse(LinkRule::NoApertures,
                      std::format("link {} names no apertures; with one zone a link joins two of its apertures", name));
    for (const ZoneId zone : { link.ZoneA, link.ZoneB })
    {
        if (FindZoneHeader(manifest, zone) != nullptr)
            continue;
        const bool level = HoldsOneZone(manifest) && manifest.Zones.front().Id == kSceneLevelZone;
        return refuse(LinkRule::ZoneUnknown,
                      level ? std::format("link {} names zone {}, which is not in this level; a link between a "
                                          "world's zones belongs to the world, so open the .sworld that holds "
                                          "this scene",
                                          name, ZoneIdToString(zone))
                            : std::format("link {} names zone {}, which is not in this world; pick its ends "
                                          "again or choose a zone the world has",
                                          name, ZoneIdToString(zone)));
    }
    return std::nullopt;
}

std::optional<DocumentCookInput> CollectLevelCookInput(const EditorDocument& document,
                                                       const std::filesystem::path& assetsRoot,
                                                       double cellSize,
                                                       LoggingProvider& logging,
                                                       RuntimeAssets* assets,
                                                       const LightingCookParams& lightmapParams,
                                                       const DocumentCookOptions& options,
                                                       std::string* error)
{
    CookSourceFiles files(assetsRoot, logging);
    if (!HoldsLink(document))
        return CollectDocumentCookInput(document, files, cellSize, logging, assets, lightmapParams, {}, options,
                                        error);

    WorldPartitionManifest level;
    level.Zones.push_back(ZoneHeader{
        .Id = kSceneLevelZone,
        .Name = std::filesystem::path(document.GetDisplayName()).stem().string(),
    });
    // A dock joins two zones, and a level without a world has one.
    std::vector<AuthoredDockCookInput> docks;
    std::vector<AuthoredLinkCookInput> links;
    if (!CollectAuthoredTopology(document, docks, links, error))
        return std::nullopt;
    std::optional<ProbeHaloZone> occluders;
    const LinkCookZone zone{ .Document = &document, .Occluders = [&] {
                                if (!occluders.has_value())
                                    occluders = CollectBakeHalo(document, files, assets);
                                return std::span<const Triangle3d>(occluders->Triangles);
                            } };
    std::optional<CookedLinks> cooked = CookAuthoredLinks(std::move(level), document, {}, links, { &zone, 1 },
                                                          lightmapParams.Probe.MaxRayDistance, logging, error);
    if (!cooked.has_value())
        return std::nullopt;
    return CollectDocumentCookInput(document, files, cellSize, logging, assets, lightmapParams,
                                    WorldCookZoneInput{ .Zones = {}, .Links = cooked->Halos.front(),
                                                        .NavLinks = cooked->NavLinks.front() },
                                    options, error);
}
