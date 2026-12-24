#pragma once

// Kyusu's solid view of a level built without a GPU: each mesh it bakes is kept to be looked at.

#include "render/SceneRenderQueueBuilder.h"

#include <assets/runtime/RuntimeAssets.h>
#include <assets/static_mesh/MeshGeometry.h>
#include <core/assets/AssetLease.h>
#include <core/logging/LoggingProvider.h>
#include <render/static_mesh/StaticMeshCache.h>

#include <cstdint>
#include <format>
#include <map>
#include <vector>

class SolidViewWithoutGpu
{
public:
    SolidViewWithoutGpu(RuntimeAssets& assets, LoggingProvider& logging)
        : Meshes(logging, GpuBuffers{})
        , Bakes(BrushBakeCache::Gpu{
              .Bake = [this](const MeshGeometry& geometry) { return Bake(geometry); },
              .Destroy = [this](StaticMeshHandle mesh) { Meshes.Destroy(mesh); },
              .Lease =
                  [this, &assets](const AssetRef& material) {
                      MaterialLeases.push_back(assets.Assets.LoadLease(material.Path, AssetType::Material));
                      return MaterialHandle::FromToken(MaterialLeases.back().OpaqueToken());
                  },
              .Release = [](MaterialHandle) {},
          })
        , View(assets.Assets, Bakes, Meshes, assets.Materials, assets.MaterialSets, logging)
    {
    }

    static GpuStaticMesh ResidentOf(const MeshGeometry& geometry)
    {
        GpuStaticMesh mesh;
        mesh.LocalBounds = geometry.LocalBounds;
        mesh.Sections = geometry.Sections;
        return mesh;
    }

    StaticMeshCache Meshes;
    std::map<std::uint64_t, MeshGeometry> Baked; // by handle token
    BrushBakeCache Bakes;
    SceneRenderQueueBuilder View;

private:
    StaticMeshHandle Bake(const MeshGeometry& geometry)
    {
        const StaticMeshHandle mesh = Meshes.Adopt(std::format("baked/{}", Baked.size()), ResidentOf(geometry));
        Baked.emplace(mesh.ToToken(), geometry);
        return mesh;
    }

    std::vector<AssetLease> MaterialLeases;
};
