#pragma once

#include "ChainPlan.h"
#include "PlacementSite.h"

#include <ecs/EntityId.h>
#include <math/geometry/3d/Transform3d.h>

#include <cstdint>
#include <optional>
#include <string>

// What a placement puts down: a scene source placed as an instance, or a new
// entity carrying one placeable component (none for a bare entity).
struct PlacementSubject
{
    enum class Kind : std::uint8_t
    {
        SceneSource,
        Entity,
    };
    Kind What = Kind::Entity;
    // The scene source's asset path, or the placeable component's JSON key.
    std::string Key;
    // The path of the asset a component is placed with (PlacementRules); empty for one that asks for none.
    std::string HeldAssetPath = {};

    bool operator==(const PlacementSubject&) const = default;
};

// One placement as it stands before it is made: what, where, on what, and how it is
// turned, with the transform it will be written with. Whatever shows it and
// whatever commits it read this one value; nothing recomputes it.
struct PendingPlacement
{
    PlacementSubject Subject;
    PlacementSite Site = {};
    EntityId LandedOn = {}; // none on the grid, and for a chain
    float Yaw = 0.0f;
    Transform3f Placement = Transform3f::Identity();
    // Why the document refuses the subject; empty when it can be placed.
    std::string Refusal = {};
    // A chain of the subject, whose first link is at Placement; none places the subject once.
    std::optional<ChainPlan> Chain = {};
};

[[nodiscard]] inline PendingPlacement PendingChain(const PlacementSubject& prefab, const ChainPlan& plan)
{
    const PlacementSite anchor = UprightSite(plan.From.Point);
    return { .Subject = prefab,
             .Site = anchor,
             .Placement = plan.Links.empty() ? PlacementTransform(anchor, 0.0f) : plan.Links.front(),
             .Refusal = plan.Refusal,
             .Chain = plan };
}
