#include "DecalFigure.h"

#include <app/Engine.h>
#include <app/GameContexts.h>
#include <app/RuntimeContent.h>
#include <assets/runtime/RuntimeAssets.h>
#include <assets/static_mesh/StaticMeshPrimitives.h>
#include <math/Angle.h>
#include <render/DecalClip.h>
#include <render/StaticMeshComponent.h>
#include <world/transform/TransformComponents.h>
#include <zone/ZoneId.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

namespace
{
constexpr std::string_view kSign = "asset://materials/decals/sign.smat";
constexpr std::string_view kGrime = "asset://materials/decals/grime.smat";

struct DecalPlacement
{
    std::string_view Material;
    DecalBox Box;
};

struct DecalFigureLayout
{
    // Where the walls stand that something else draws: a unit cube's pose each.
    std::vector<Transform3f> Walls;
    std::vector<DecalPlacement> Decals;
};

// A picture on an upright wall whose face looks along `yawDegrees`, turned about up from +Z.
DecalBox UprightDecal(Vec3d center, float yawDegrees, Vec3d size)
{
    return DecalBox{ .Center = center,
                     .Rotation = Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(yawDegrees)),
                     .Size = size };
}

Transform3f WallBetween(Vec3d low, Vec3d high)
{
    return Transform3f{ (low + high) * 0.5f, Quatf::Identity(), high - low };
}

// golden_linked_views: over the side and top of the flush link's opening, which cuts them with its wall.
DecalFigureLayout AcrossOpeningFigure()
{
    DecalFigureLayout layout;
    layout.Walls = { WallBetween(Vec3d{ 1.5f, 0.0f, 4.0f }, Vec3d{ 6.0f, 4.0f, 4.2f }) };
    layout.Decals = {
        { kSign, UprightDecal(Vec3d{ 2.3f, 1.9f, 4.0f }, 180.0f, Vec3d{ 1.4f, 0.7f, 0.1f }) },
        { kGrime, UprightDecal(Vec3d{ 3.6f, 3.1f, 4.0f }, 180.0f, Vec3d{ 1.4f, 1.4f, 0.1f }) },
    };
    return layout;
}

// golden_linked_views: on the far room's back wall, so a view through the head_on link draws decals.
DecalFigureLayout FarRoomFigure()
{
    DecalFigureLayout layout;
    layout.Walls = { WallBetween(Vec3d{ 32.0f, 0.0f, -6.2f }, Vec3d{ 48.0f, 5.0f, -6.0f }) };
    layout.Decals = { { kSign, UprightDecal(Vec3d{ 41.2f, 2.0f, -6.0f }, 0.0f, Vec3d{ 3.6f, 1.8f, 0.2f }) } };
    return layout;
}

// Over the opening's side on render_host.link's free_wall_far_out: the bias holds, tilted and 2 km out.
DecalFigureLayout FarOutFigure()
{
    const Transform3f end{ Vec3d{ 1413.7f, 60.3f, -1414.9f },
                           Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(143.0f))
                               * Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(-23.0f)),
                           Vec3d::One() };
    DecalFigureLayout layout;
    layout.Walls = { Transform3f{ end.TransformPoint(Vec3d{ 2.3f, 1.1f, 0.15f }), end.Rotation, Vec3d{ 17.3f, 9.1f, 0.3f } } };
    const DecalBox sign{ .Center = end.TransformPoint(Vec3d{ -3.0f, 0.0f, 0.0f }),
                         .Rotation = end.Rotation * Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(180.0f)),
                         .Size = Vec3d{ 3.2f, 1.6f, 0.2f } };
    layout.Decals = { { kSign, sign } };
    return layout;
}

// golden_reflecting_surfaces: flat on the polished floor, over what that reflects of the wall and the block.
DecalFigureLayout PolishedFloorFigure()
{
    DecalFigureLayout layout;
    layout.Walls = { WallBetween(Vec3d{ -5.5f, -3.5f, -4.5f }, Vec3d{ 0.0f, -2.0f, 4.5f }) };
    const DecalBox sign{ .Center = Vec3d{ -1.2f, -2.0f, 0.2f },
                         .Rotation = Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(-90.0f)),
                         .Size = Vec3d{ 1.8f, 0.9f, 0.2f } };
    layout.Decals = { { kSign, sign } };
    return layout;
}

std::optional<DecalFigureLayout> LayoutOfFigure(std::string_view name)
{
    if (name == "across_opening")
        return AcrossOpeningFigure();
    if (name == "far_room")
        return FarRoomFigure();
    if (name == "far_out")
        return FarOutFigure();
    if (name == "polished_floor")
        return PolishedFloorFigure();
    return std::nullopt;
}

MeshGeometry AsMesh(DecalGeometry decal)
{
    MeshGeometry mesh;
    mesh.Sections = { StaticMeshSection{ .IndexCount = static_cast<std::uint32_t>(decal.Indices.size()),
                                         .VertexCount = static_cast<std::uint32_t>(decal.Vertices.size()),
                                         .LocalBounds = decal.Bounds } };
    mesh.LocalBounds = decal.Bounds;
    mesh.Vertices = std::move(decal.Vertices);
    mesh.Indices = std::move(decal.Indices);
    return mesh;
}

// The entity's component keeps the mesh and the material resident once this has let go of them.
EntityId PlaceDecal(World& world, StoragePartitionId partition, RuntimeAssets& assets, const Transform3f& pose,
                    const MeshGeometry& mesh, const DecalPlacement& decal)
{
    const AssetLease material = assets.Assets.LoadLease(decal.Material, AssetType::Material);
    const MaterialHandle materialHandle = MaterialHandle::FromToken(material.OpaqueToken());
    const StaticMeshHandle meshHandle = assets.StaticMeshes->Create(mesh);
    const MaterialSetHandle materials = assets.MaterialSets.Acquire(std::span(&materialHandle, 1));

    const EntityId entity = world.CreateEntity(partition);
    world.AddComponent<LocalTransform>(entity, LocalTransform{ pose });
    world.AddComponent<WorldTransform>(entity, WorldTransform{ pose });
    world.AddComponent<StaticMeshComponent>(entity, StaticMeshComponent{ .Mesh = meshHandle, .Materials = materials });

    assets.StaticMeshes->Release(meshHandle);
    assets.MaterialSets.Release(materials);
    return entity;
}
}

DecalFigureSystem::DecalFigureSystem(Engine& engine, DecalFigure& figure)
    : EnginePtr(&engine)
    , Figure(figure)
{
}

void DecalFigureSystem::FrameUpdate(FrameUpdateContext& ctx)
{
    if (Figure.Name.empty() || Figure.Placed)
        return;
    const RuntimeZoneRecord* zone = EnginePtr->World().FindZone(kSceneLevelZone);
    if (zone == nullptr)
        return;
    PlaceFigure(ctx.Entities, zone->Partition);
    Figure.Placed = true;
}

void DecalFigureSystem::PlaceFigure(World& world, StoragePartitionId partition)
{
    const std::optional<DecalFigureLayout> layout = LayoutOfFigure(Figure.Name);
    if (!layout.has_value())
    {
        EnginePtr->Logging().GetLogger<DecalFigureSystem>().Error("render_host.decals: no figure named '{}'", Figure.Name);
        return;
    }
    RuntimeAssets& assets = EnginePtr->Content().Assets();
    const MeshGeometry cube = StaticMeshPrimitives::BuildCube(1.0f);
    for (const DecalPlacement& decal : layout->Decals)
        for (const Transform3f& wall : layout->Walls)
        {
            DecalGeometry clipped = ClipToDecalBox({ cube.Vertices, cube.Indices, wall }, decal.Box);
            if (!clipped.Indices.empty())
                Figure.Entities.push_back(PlaceDecal(world, partition, assets, wall, AsMesh(std::move(clipped)), decal));
        }
}
