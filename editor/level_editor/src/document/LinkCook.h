#pragma once

#include "document/DocumentCook.h"

#include <math/spatial/TriangleBvh.h>
#include <assets/cook/LinkedLightTransport.h>
#include <ecs/EntityId.h>
#include <navigation/NavigationFile.h>
#include <physics/components/CharacterController.h>
#include <zone/ContentRiskRecord.h>
#include <zone/WorldPartitionManifest.h>
#include <zone/WorldTopologyCook.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Who links are judged and drawn for until a game names its own character (docs/deferred.md).
inline constexpr CharacterController kDefaultCharacter{};
inline constexpr float kDefaultCharacterHeight = kDefaultCharacter.Height;

class EditorDocument;
class LoggingProvider;

// One zone a link cook reads. Occluders is asked only when a link carries light.
struct LinkCookZone
{
    const EditorDocument* Document = nullptr;
    std::function<std::span<const Triangle3d>()> Occluders;
};

// What a set of zones' links compile to, per zone in manifest order.
struct CookedLinks
{
    WorldPartitionManifest Manifest;
    std::vector<std::vector<LinkedBakeHalo>> Halos;
    std::vector<std::vector<NavLinkRecord>> NavLinks;
};

// The links `linkHost` holds, judged and compiled over `zones`, one per manifest
// zone in order. docs/zone/links.md, "Cook".
[[nodiscard]] std::optional<CookedLinks> CookAuthoredLinks(WorldPartitionManifest manifest,
                                                           const EditorDocument& linkHost,
                                                           std::span<const AuthoredDockCookInput> docks,
                                                           std::span<const AuthoredLinkCookInput> links,
                                                           std::span<const LinkCookZone> zones,
                                                           float probeRayDistance,
                                                           LoggingProvider& logging,
                                                           std::string* error);

// The links `document` holds, in entity order.
[[nodiscard]] std::vector<EntityId> LinkEntitiesOf(const EditorDocument& document);

// Whether a document holds a link: whether a level without a world has links
// to cook. Apertures alone name no zone to join.
[[nodiscard]] bool HoldsLink(const EditorDocument& document);

// The docks and links `linkHost` holds as the topology cook reads them. False
// with `error` set when a dock has no transform.
[[nodiscard]] bool CollectAuthoredTopology(const EditorDocument& linkHost,
                                           std::vector<AuthoredDockCookInput>& docks,
                                           std::vector<AuthoredLinkCookInput>& links,
                                           std::string* error = nullptr);

// The link apertures one zone's document holds, as the topology cook reads them.
void CollectAuthoredApertures(const EditorDocument& zoneDocument, ZoneId zone,
                              std::vector<AuthoredApertureCookInput>& apertures);

// An error for each link `zoneDocument` holds when that zone is not where its
// world keeps links: a link in a world belongs in the world scene.
void ReportLinksOutsideHost(const EditorDocument& zoneDocument, ZoneId zone, const WorldPartitionManifest& manifest,
                            std::vector<ContentRiskRecord>& records);

// The ids of the links these records hold an error for. No game is cooked with one.
[[nodiscard]] std::set<std::uint64_t> RefusedLinks(std::span<const ContentRiskRecord> records);

// The rule of a link both ways that tilts whoever falls into its end in a floor.
inline constexpr std::string_view kArrivesTilted = "partition.link.arrives_tilted";

// ValidateAuthoredLinks for the default character, and for each link it finds no error in, whether it carries
// somebody off their feet (kArrivesTilted). docs/zone/links.md, "Validation".
[[nodiscard]] std::vector<ContentRiskRecord> JudgeAuthoredLinks(const WorldPartitionManifest& manifest,
                                                                std::span<const AuthoredDockCookInput> docks,
                                                                std::span<const AuthoredLinkCookInput> links,
                                                                std::span<const AuthoredApertureCookInput> apertures,
                                                                std::span<const ZoneId> collectedZones);

// Whether `manifest` holds one zone: a link there joins two of its apertures,
// and a demand edge has no other zone to stream.
[[nodiscard]] bool HoldsOneZone(const WorldPartitionManifest& manifest);

// The error for a link `manifest` cannot hold: one that joins nothing in a
// one-zone manifest, or names a zone it lacks. The cook refuses what this finds.
[[nodiscard]] std::optional<ContentRiskRecord> LinkRefusedByManifest(const WorldPartitionManifest& manifest,
                                                                     const WorldLink& link);

// A level cooked without a world: when it holds a link, its links compile as a
// one-zone world's (docs/zone/links.md, "A level without a world"); otherwise
// this is CollectDocumentCookInput with nothing from a world.
[[nodiscard]] std::optional<DocumentCookInput> CollectLevelCookInput(
    const EditorDocument& document,
    const std::filesystem::path& assetsRoot,
    double cellSize,
    LoggingProvider& logging,
    RuntimeAssets* assets = nullptr,
    const LightingCookParams& lightmapParams = {},
    const DocumentCookOptions& options = {},
    std::string* error = nullptr);
