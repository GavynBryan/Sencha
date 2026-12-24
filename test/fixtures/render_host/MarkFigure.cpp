#include "MarkFigure.h"

#include <app/Engine.h>
#include <app/GameContexts.h>
#include <app/RuntimeContent.h>
#include <assets/runtime/RuntimeAssets.h>
#include <render/decal_marks/DecalMarks.h>
#include <world/RuntimeWorld.h>
#include <zone/ZoneId.h>

#include <cmath>
#include <string_view>

namespace
{
constexpr std::string_view kOnTheCrate = "crate";

// On the wall right of the opening, in room A: three in a pile, one half faded and one nearly gone, one cut by
// the opening's side, and three apart.
std::vector<MarkSpot> SpotsOnTheWall()
{
    const Vec3d outOfTheWall = Vec3d::Backward();
    return {
        { Vec3d{ 2.35f, 2.45f, 4.2f }, outOfTheWall },
        { Vec3d{ 2.5f, 2.56f, 4.2f }, outOfTheWall, 0.8f },
        { Vec3d{ 2.5f, 2.38f, 4.2f }, outOfTheWall, 0.6f },
        { Vec3d{ 3.6f, 2.5f, 4.2f }, outOfTheWall, 1.0f, 0.5f },
        { Vec3d{ 4.5f, 2.5f, 4.2f }, outOfTheWall, 1.0f, 0.2f },
        { Vec3d{ 1.55f, 1.6f, 4.2f }, outOfTheWall },
        { Vec3d{ 2.6f, 1.3f, 4.2f }, outOfTheWall, 0.5f },
        { Vec3d{ 3.4f, 1.4f, 4.2f }, outOfTheWall, 1.3f },
        { Vec3d{ 4.6f, 1.3f, 4.2f }, outOfTheWall },
    };
}

// On the crate of straddle_head_on, over the line where the link's plane cuts its top and its right side.
std::vector<MarkSpot> SpotsOnTheCrate()
{
    const Vec3d outOfItsFront{ 0.5f, 0.0f, 0.8660254f };
    const Vec3d outOfItsRight{ 0.8660254f, 0.0f, -0.5f };
    return {
        { Vec3d{ 0.3f, 2.1f, 4.2f }, Vec3d::Up() },
        { Vec3d{ 0.35f, 2.1f, 4.75f }, Vec3d::Up(), 0.7f },
        { Vec3d{ 0.704f, 1.75f, 4.2f }, outOfItsRight, 0.8f },
        { Vec3d{ 0.848f, 1.35f, 4.45f }, outOfItsRight, 0.6f },
        { Vec3d{ 0.55f, 1.75f, 4.933f }, outOfItsFront, 0.7f },
    };
}

// All over room A's end wall but its opening, no two in a pile.
std::vector<MarkSpot> SpotsOfACrowd()
{
    constexpr float kApart = 0.22f;
    constexpr int kAcross = 54;
    constexpr int kUp = 18;
    std::vector<MarkSpot> spots;
    for (int row = 0; row < kUp; ++row)
        for (int column = 0; column < kAcross; ++column)
        {
            const Vec3d point{ (static_cast<float>(column) - 0.5f * (kAcross - 1)) * kApart,
                               (static_cast<float>(row) + 0.5f) * kApart, 4.2f };
            const bool inTheOpening = std::abs(point.X) < 1.5f && point.Y > 0.8f && point.Y < 3.2f;
            if (!inTheOpening && spots.size() < kDefaultMaxDecalPieces)
                spots.push_back({ point, Vec3d::Backward(), 0.5f });
        }
    return spots;
}

std::vector<MarkSpot> SpotsOfFigure(std::string_view name)
{
    if (name == "wall")
        return SpotsOnTheWall();
    if (name == kOnTheCrate)
        return SpotsOnTheCrate();
    if (name == "crowd")
        return SpotsOfACrowd();
    return {};
}
} // namespace

MarkFigureSystem::MarkFigureSystem(Engine& engine, MarkFigure& figure, const std::vector<EntityId>& linkEntities)
    : EnginePtr(&engine)
    , Figure(figure)
    , LinkEntities(linkEntities)
{
}

void MarkFigureSystem::FrameUpdate(FrameUpdateContext& ctx)
{
    const bool onTheCrate = Figure.Name == kOnTheCrate;
    DecalMarks* marks = ctx.Entities.TryGetResource<DecalMarks>();
    if (Figure.Name.empty() || marks == nullptr || EnginePtr->World().FindZone(kSceneLevelZone) == nullptr
        || (onTheCrate && LinkEntities.empty()))
        return;
    if (!Figure.Kind.has_value())
    {
        Figure.Kind.emplace(Figure.KindPath, kDecalMarkType);
        Figure.Spots = SpotsOfFigure(Figure.Name);
        if (Figure.Spots.empty())
            EnginePtr->Logging().GetLogger<MarkFigureSystem>().Error("render_host.marks: no figure named '{}'", Figure.Name);
    }
    RuntimeAssets& assets = EnginePtr->Content().Assets();
    if (const DecalMarkDefinition* kind = Figure.Kind->Get(assets.Assets, assets.DataAssets))
        MarkNextSpots(*marks, *kind, onTheCrate ? LinkEntities.back() : EntityId{});
}

void MarkFigureSystem::MarkNextSpots(DecalMarks& marks, const DecalMarkDefinition& kind, EntityId target)
{
    MaterialCache& materials = EnginePtr->Content().Assets().Materials;
    for (; Figure.SpotsMarked < Figure.Spots.size(); ++Figure.SpotsMarked)
    {
        // So long that no mark fades visibly before its picture is taken, however late that is.
        constexpr float kFadeSeconds = 1.0e9f;
        constexpr float kLifetimeSeconds = 1.0f;
        const MarkSpot& spot = Figure.Spots[Figure.SpotsMarked];
        const DecalMarkPlace place{ .Point = spot.Point,
                                    .Normal = spot.Normal,
                                    .Target = target,
                                    .Seed = Figure.SpotsMarked,
                                    .Scale = spot.Scale };
        const bool waits = marks.Leave({ .Material = materials.AcquireOwned(kind.Material),
                                         .Box = DecalBoxOfMark(kind, place),
                                         .Target = place.Target,
                                         .LifetimeSeconds = kLifetimeSeconds,
                                         .FadeSeconds = kFadeSeconds,
                                         .AgeSeconds = kLifetimeSeconds + (1.0f - spot.Opacity) * kFadeSeconds });
        if (!waits)
            return;
    }
}
