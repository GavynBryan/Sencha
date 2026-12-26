#include "DocumentLightmapBake.h"

#include "CookArtifactPaths.h"
#include "CookProfile.h"
#include "CookStepProgress.h"
#include "DocumentCookContext.h"
#include "DocumentCookOutput.h"
#include "DocumentCookReuse.h"

#include <assets/cook/AmbientOcclusionBake.h>
#include <assets/cook/DirectLightBake.h>
#include <assets/cook/LightmapRaster.h>
#include <assets/cook/ProbeBake.h>
#include <assets/cook/TextureCook.h>
#include <assets/texture/TextureSerializer.h>
#include <render/ZoneLightmapComponent.h>
#include <assets/static_mesh/MeshGeometry.h>
#include <math/geometry/3d/EvenDirections.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace
{
    // Gather each chart's world triangles (positions + smoothed normals + chart
    // grid UVs) from the pre-weld cell faces, then the placement charts. Each
    // chart's span holds only its own surface: a boundary luxel bakes the
    // one-sided limit of its own chart, so an illumination step on a chart seam
    // stays crisp instead of averaging both sides into the shared boundary texels.
    std::vector<std::vector<LightmapRasterTriangle>> GatherChartTriangles(
        const DocumentCookSnapshot& snapshot, const std::vector<BrushCell>& cells,
        const LightmapAtlasLayout& atlasLayout)
    {
        std::vector<std::vector<LightmapRasterTriangle>> chartTriangles(
            atlasLayout.Rects.size());
        const float luxel = atlasLayout.EffectiveLuxelSize;
        for (const BrushCell& cell : cells)
            for (const CookFace& face : cell.Faces)
            {
                if (face.Chart >= chartTriangles.size())
                    continue;
                for (std::size_t i = 0; i + 2 < face.Triangles.size()
                     && i + 2 < face.ChartUv.size(); i += 3)
                {
                    LightmapRasterTriangle tri;
                    for (int k = 0; k < 3; ++k)
                    {
                        tri.Uv[k] = Vec2d{ face.ChartUv[i + k].X / luxel,
                                           face.ChartUv[i + k].Y / luxel };
                        tri.Position[k] = face.Triangles[i + k].Position + cell.Origin;
                        tri.Normal[k] = face.Triangles[i + k].Normal;
                    }
                    chartTriangles[face.Chart].push_back(tri);
                }
            }

        // Placement charts: sheet UVs scale into the rect's grid points; the luxel
        // bake then runs on the placed world triangles like any chart.
        for (const LightmapPlacement& placement : snapshot.Placements)
        {
            const float pointsU = std::ceil(placement.WorldExtent.X / luxel);
            const float pointsV = std::ceil(placement.WorldExtent.Y / luxel);
            const MeshGeometry& geometry = *placement.Geometry;
            if (placement.Chart >= chartTriangles.size())
                continue;
            std::vector<LightmapRasterTriangle>& out = chartTriangles[placement.Chart];
            for (std::size_t i = 0; i + 2 < geometry.Indices.size(); i += 3)
            {
                LightmapRasterTriangle tri;
                for (int k = 0; k < 3; ++k)
                {
                    const StaticMeshVertex& vertex = geometry.Vertices[geometry.Indices[i + k]];
                    tri.Uv[k] = Vec2d{ vertex.LightmapU / 65535.0f * pointsU,
                                       vertex.LightmapV / 65535.0f * pointsV };
                    tri.Position[k] = placement.ToWorld.TransformPoint(vertex.Position);
                    tri.Normal[k] =
                        placement.ToWorld.TransformVector(vertex.Normal).Normalized();
                }
                out.push_back(tri);
            }
        }
        return chartTriangles;
    }

    // Resolve one sample map per chart. Direct and AO both bake over these, so
    // the expensive rasterization runs once even when both channels are fresh.
    std::vector<LightmapSurfaceSamples> ResolveChartSampleMaps(
        const DocumentCookSnapshot& snapshot, const std::vector<BrushCell>& cells,
        const LightmapAtlasLayout& atlasLayout, const TriangleBvh& occluders)
    {
        const std::vector<std::vector<LightmapRasterTriangle>> chartTriangles =
            GatherChartTriangles(snapshot, cells, atlasLayout);
        std::vector<LightmapSurfaceSamples> maps;
        maps.reserve(chartTriangles.size());
        for (std::size_t c = 0; c < chartTriangles.size(); ++c)
            maps.push_back(ResolveLightmapSurfaceSamples(
                chartTriangles[c], atlasLayout.Rects[c], occluders,
                snapshot.Lighting.Shading.NormalOffset));
        return maps;
    }

    std::optional<CookedArtifact> StageAtlas(const DocumentCookContext& ctx, std::string_view file,
                                             const TextureData& atlas)
    {
        std::vector<std::byte> stex;
        (void)WriteStexToBytes(atlas, stex); // no bytes when it cannot be written, which staging refuses
        return StageArtifact(ctx, AssetType::Texture, file, stex);
    }

    bool BakeFreshDirect(const DocumentCookContext& ctx,
                         const std::vector<LightmapSurfaceSamples>& sampleMaps,
                         const LightmapAtlasLayout& atlasLayout,
                         const DocumentCookSnapshot& snapshot, const TriangleBvh& occluders,
                         std::span<const LinkedBakeDomain> linkedDomains,
                         std::optional<CookedArtifact>& directArtifact)
    {
        DocumentCookResult& result = ctx.Result;
        CookStepProgress& progress = ctx.Progress;
        std::vector<std::uint32_t> atlasPixels(
            static_cast<std::size_t>(atlasLayout.Width) * atlasLayout.Height, 0u);
        for (std::size_t c = 0; c < sampleMaps.size(); ++c)
        {
            if (progress.Cancelled(result))
                return false;
            BakeDirectLightmapChart(sampleMaps[c], atlasLayout.Rects[c], snapshot.BakeLights,
                                    occluders, snapshot.Lighting.Shading, atlasLayout.Width,
                                    atlasPixels, linkedDomains, &result.LinkedDirect);
        }

        TextureData atlas;
        atlas.Format = TexturePixelFormat::RGB9E5;
        atlas.Usage = TextureUsage::LinearData;
        atlas.Filter = TextureFilter::Linear;
        atlas.Width = atlasLayout.Width;
        atlas.Height = atlasLayout.Height;
        atlas.Mips = { TextureMipLevel{ atlasLayout.Width, atlasLayout.Height, 0,
                                        atlasPixels.size() * sizeof(std::uint32_t) } };
        atlas.Blob.resize(atlasPixels.size() * sizeof(std::uint32_t));
        std::memcpy(atlas.Blob.data(), atlasPixels.data(), atlas.Blob.size());

        directArtifact = StageAtlas(ctx, kLightmapAtlasFile, atlas);
        return directArtifact.has_value();
    }

    bool BakeFreshAo(const DocumentCookContext& ctx,
                     const std::vector<LightmapSurfaceSamples>& sampleMaps,
                     const LightmapAtlasLayout& atlasLayout,
                     const DocumentCookSnapshot& snapshot, const TriangleBvh& occluders,
                     std::optional<CookedArtifact>& aoArtifact)
    {
        DocumentCookResult& result = ctx.Result;
        CookStepProgress& progress = ctx.Progress;
        const LightingCookParams& params = snapshot.Lighting;
        // The AO plane initializes white: texels no chart covers (including the
        // reserved border and the (0, 0) texel unbaked items sample) must never
        // darken the ambient term.
        std::vector<std::uint8_t> aoPixels(
            static_cast<std::size_t>(atlasLayout.Width) * atlasLayout.Height, 255u);
        const std::vector<Vec3d> rayTable = EvenDirections(params.Ao.RayCount);
        AmbientOcclusionBakeParams aoBake;
        aoBake.MaxDistance = params.Ao.MaxDistance;
        aoBake.NormalOffset = params.Shading.NormalOffset;
        aoBake.RayTable = rayTable;
        for (std::size_t c = 0; c < sampleMaps.size(); ++c)
        {
            if (progress.Cancelled(result))
                return false;
            BakeAmbientOcclusionChart(sampleMaps[c], atlasLayout.Rects[c], occluders, aoBake,
                                      atlasLayout.Width, aoPixels);
        }

        TextureData aoAtlas;
        aoAtlas.Format = TexturePixelFormat::R8;
        aoAtlas.Usage = TextureUsage::LinearData;
        aoAtlas.Filter = TextureFilter::Linear;
        aoAtlas.Width = atlasLayout.Width;
        aoAtlas.Height = atlasLayout.Height;
        aoAtlas.Mips = { TextureMipLevel{ atlasLayout.Width, atlasLayout.Height, 0,
                                          aoPixels.size() } };
        aoAtlas.Blob.assign(aoPixels.begin(), aoPixels.end());

        aoArtifact = StageAtlas(ctx, kAoAtlasFile, aoAtlas);
        return aoArtifact.has_value();
    }
} // namespace

bool BakeDocumentLightmap(const DocumentCookContext& ctx,
                          const DocumentCookSnapshot& snapshot,
                          const std::vector<BrushCell>& cells,
                          const LightmapAtlasLayout& atlasLayout,
                          const TriangleBvh& occlusionBvh,
                          std::span<const LinkedBakeDomain> linkedDomains,
                          const DocumentCookReuse& reuse,
                          JsonValue::Array& cellEntities,
                          std::optional<CookedArtifact>& directArtifact,
                          std::optional<CookedArtifact>& aoArtifact)
{
    CookStepProgress& progress = ctx.Progress;
    DocumentCookResult& result = ctx.Result;

    result.DirectLightCount = snapshot.BakeLights.size();
    result.LightmapAtlasWidth = atlasLayout.Width;
    result.LightmapAtlasHeight = atlasLayout.Height;
    result.EffectiveLuxelSize = atlasLayout.EffectiveLuxelSize;

    const bool aoEnabled = snapshot.Lighting.Ao.Enabled;
    const bool directReuse = reuse.Direct.has_value();
    const bool aoReuse = aoEnabled && reuse.Ao.has_value();

    // Direct and AO share one sample map, so resolve it once when either channel
    // bakes fresh; both reused means no rasterization at all.
    std::vector<LightmapSurfaceSamples> sampleMaps;
    if (!directReuse || (aoEnabled && !aoReuse))
        sampleMaps = ResolveChartSampleMaps(snapshot, cells, atlasLayout, occlusionBvh);

    progress.Begin(CookStepIds::DirectLightmap);
    if (directReuse)
    {
        directArtifact = RestoreKeptStep(ctx, *reuse.Direct);
        if (!directArtifact)
            return false;
        result.ReusedSteps.push_back(std::string(CookStepIds::DirectLightmap));
    }
    else if (!BakeFreshDirect(ctx, sampleMaps, atlasLayout, snapshot, occlusionBvh,
                              linkedDomains, directArtifact))
        return false;
    progress.Complete();

    if (aoEnabled)
    {
        progress.Begin(CookStepIds::AmbientOcclusion);
        if (aoReuse)
        {
            aoArtifact = RestoreKeptStep(ctx, *reuse.Ao);
            if (!aoArtifact)
                return false;
            result.ReusedSteps.push_back(std::string(CookStepIds::AmbientOcclusion));
        }
        else if (!BakeFreshAo(ctx, sampleMaps, atlasLayout, snapshot, occlusionBvh, aoArtifact))
            return false;
        progress.Complete();
    }

    cellEntities.push_back(BuildZoneLightmapEntity(
        directArtifact->Path, aoEnabled ? std::optional(aoArtifact->Path) : std::nullopt));
    return true;
}

JsonValue BuildZoneLightmapEntity(const std::string& directPath, const std::optional<std::string>& aoPath)
{
    JsonValue::Object fields{ { "texture", JsonValue(directPath) } };
    if (aoPath)
        fields.push_back({ "ao", JsonValue(*aoPath) });
    return JsonValue(JsonValue::Object{
        { "components", JsonValue(JsonValue::Object{
            { std::string(TypeSchema<ZoneLightmapComponent>::Name), JsonValue(std::move(fields)) },
        }) },
    });
}
