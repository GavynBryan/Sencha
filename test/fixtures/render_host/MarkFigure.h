#pragma once

#include <assets/data/DataAssetLease.h>
#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <render/decal_marks/DecalMarkDefinition.h>

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

class DecalMarks;
class Engine;
struct FrameUpdateContext;

struct MarkSpot
{
    Vec3d Point;
    Vec3d Normal;
    float Scale = 1.0f;
    float Opacity = 1.0f; // held for as long as a capture runs
};

// Marks left on golden_linked_views, once it is resident. What each figure shows is written in
// docs/renderer/decals.md, "Golden figures".
struct MarkFigure
{
    std::string Name;
    std::string KindPath = "asset://marks/golden_dent.sdata";
    std::optional<DataAssetLease<DecalMarkDefinition>> Kind;
    std::vector<MarkSpot> Spots;
    std::size_t SpotsMarked = 0;

    [[nodiscard]] bool HasArrived() const { return Name.empty() || (Kind.has_value() && SpotsMarked == Spots.size()); }
};

struct MarkFigureSystem
{
    // `linkEntities` are what render_host.link's figure placed, its crate last.
    MarkFigureSystem(Engine& engine, MarkFigure& figure, const std::vector<EntityId>& linkEntities);

    void FrameUpdate(FrameUpdateContext& ctx);

private:
    // As many as may wait at once; the rest next time.
    void MarkNextSpots(DecalMarks& marks, const DecalMarkDefinition& kind, EntityId target);

    Engine* EnginePtr;
    MarkFigure& Figure;
    const std::vector<EntityId>& LinkEntities;
};
