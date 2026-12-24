#pragma once

#include "PlacementSite.h"

#include "resources/ActiveResources.h"

#include <core/assets/AssetLease.h>
#include <ecs/EntityId.h>
#include <math/geometry/3d/Transform3d.h>

#include <cstddef>
#include <span>
#include <string>
#include <string_view>

class EditorDocument;

// What placing a component on its own asks for beyond a spot: docs/editor/placement.md, "What a component asks for".
struct ComponentPlacing
{
    std::string_view Key; // the component's JSON key
    PlacementPose Pose = PlacementPose::Standing;
    // The asset it is placed with, held as the tool's own; none for a component that starts at its defaults.
    std::span<const ResourceRole> PlacedWith = {};
    // Why the asset at `inHand` will not do, or will not on `landedOn`; empty when it will.
    std::string (*Refusal)(const std::string& inHand, EntityId landedOn, const EditorDocument& document) = nullptr;
    // What it is placed as a child of where it lands on `landedOn`; none for one that stands on its own.
    EntityId (*ParentOn)(const EditorDocument& document, EntityId landedOn) = nullptr;
    // Writes what it starts as over its defaults, and returns the hold on the asset until an entity carries it.
    AssetLease (*Start)(const EditorDocument& document, const std::string& inHand, EntityId parent,
                        const Transform3f& placement, std::span<std::byte> component) = nullptr;
};

// One that asks for nothing where `key` names no component that does.
[[nodiscard]] const ComponentPlacing& PlacingOf(std::string_view key);
