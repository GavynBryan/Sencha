#pragma once

#include <assets/cook/BakeBvh.h>
#include <assets/cook/LinkedLightTransport.h>
#include <navigation/NavigationFile.h>
#include <zone/WorldPartitionManifest.h>
#include <zone/WorldTopologyCook.h>

#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

class EditorDocument;
class LoggingProvider;

// One zone a link cook reads. Occluders is asked only when a link carries light.
struct LinkCookZone
{
    const EditorDocument* Document = nullptr;
    std::function<std::span<const BakeTriangle>()> Occluders;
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

// Whether a document holds a link or an aperture: whether a level without a
// world has links to cook.
[[nodiscard]] bool HoldsLinkEntities(const EditorDocument& document);
