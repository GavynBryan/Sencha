#include "DocumentCookFingerprints.h"

#include "CellArtifactCook.h"
#include "CookGraph.h"

#include <assets/cook/CookFingerprint.h>
#include <core/hash/ContentHash.h>
#include <core/json/JsonStringify.h>
#include <assets/static_mesh/MeshGeometry.h>
#include <render/SectionsByMaterial.h>
#include <render/ZoneLightmapComponent.h>
#include <world/scene/SmapFormat.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <algorithm>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace
{
    void AddVec2(CookFingerprint& fingerprint, std::string_view field, const Vec2d& value)
    {
        fingerprint.AddFloat(std::string(field) + ".x", value.X)
            .AddFloat(std::string(field) + ".y", value.Y);
    }

    void AddVec3(CookFingerprint& fingerprint, std::string_view field, const Vec3d& value)
    {
        fingerprint.AddFloat(std::string(field) + ".x", value.X)
            .AddFloat(std::string(field) + ".y", value.Y)
            .AddFloat(std::string(field) + ".z", value.Z);
    }

    void AddQuat(CookFingerprint& fingerprint, std::string_view field, const Quatf& value)
    {
        AddVec3(fingerprint, field, Vec3d(value.X, value.Y, value.Z));
        fingerprint.AddFloat(std::string(field) + ".w", value.W);
    }

    void AddVertex(CookFingerprint& fingerprint, const StaticMeshVertex& vertex)
    {
        AddVec3(fingerprint, "position", vertex.Position);
        AddVec3(fingerprint, "normal", vertex.Normal);
        AddVec2(fingerprint, "uv0", vertex.Uv0);
        fingerprint.AddFloat("tangent.x", vertex.Tangent.X)
            .AddFloat("tangent.y", vertex.Tangent.Y)
            .AddFloat("tangent.z", vertex.Tangent.Z)
            .AddFloat("tangent.w", vertex.Tangent.W)
            .AddU32("lightmap_u", vertex.LightmapU)
            .AddU32("lightmap_v", vertex.LightmapV);
    }

    void AddMat4(CookFingerprint& fingerprint, std::string_view field, const Mat4& value)
    {
        for (int row = 0; row < 4; ++row)
            for (int column = 0; column < 4; ++column)
                fingerprint.AddFloat(
                    std::string(field) + "." + std::to_string(row)
                        + "." + std::to_string(column),
                    value[row][column]);
    }

    void AddDecalMaterials(CookFingerprint& fingerprint, const std::set<std::string, std::less<>>& materials)
    {
        for (const std::string& material : materials)
            fingerprint.AddString("decal_material", material);
    }

    void AddFaces(CookFingerprint& fingerprint, std::span<const CookFace> faces)
    {
        fingerprint.AddU64("face_count", faces.size());
        for (const CookFace& face : faces)
        {
            fingerprint.AddString("material", face.Material.Path)
                .AddU32("chart", face.Chart)
                .AddU64("vertex_count", face.Triangles.size());
            for (const StaticMeshVertex& vertex : face.Triangles)
                AddVertex(fingerprint, vertex);
            fingerprint.AddU64("chart_uv_count", face.ChartUv.size());
            for (const Vec2d& uv : face.ChartUv)
                AddVec2(fingerprint, "chart_uv", uv);
        }
    }

    // The brush identity covers resolved materials, post-transform triangles,
    // chart topology, and chart coordinates. Editor-only state never enters it.
    uint64_t HashBrushInputs(std::span<const CookBrushGeometry> brushes, double cellSize)
    {
        CookFingerprint fingerprint("brush_cells", 2);
        fingerprint.AddDouble("cell_size", cellSize)
            .AddU64("brush_count", brushes.size());
        for (const CookBrushGeometry& brush : brushes)
        {
            AddFaces(fingerprint, brush.Faces);
        }
        return fingerprint.Value();
    }

    uint64_t HashDirectLights(std::span<const BakeDirectLight> lights)
    {
        CookFingerprint fingerprint("bake_direct_lights", 2);
        fingerprint.AddU64("light_count", lights.size());
        for (const BakeDirectLight& light : lights)
        {
            fingerprint.AddU32("kind", static_cast<std::uint32_t>(light.Kind));
            AddVec3(fingerprint, "position", light.Position);
            AddVec3(fingerprint, "color", light.Color);
            fingerprint.AddFloat("intensity", light.Intensity)
                .AddFloat("range", light.Range);
            AddVec3(fingerprint, "direction", light.Direction);
            fingerprint.AddFloat("cone_scale", light.ConeScale)
                .AddFloat("cone_offset", light.ConeOffset);
        }
        return fingerprint.Value();
    }

    uint64_t HashPlacements(std::span<const LightmapPlacement> placements)
    {
        CookFingerprint fingerprint("lightmap_placements", 2);
        fingerprint.AddU64("placement_count", placements.size());
        for (const LightmapPlacement& placement : placements)
        {
            AddMat4(fingerprint, "to_world", placement.ToWorld);
            const std::uint32_t occluding = placement.OccludingSections;
            if (occluding != 0 && occluding != kEverySection)
                fingerprint.AddU32("occluding_sections", occluding);
            fingerprint.AddBool("casts_into_bake", occluding != 0)
                .AddU64("vertex_count", placement.Geometry->Vertices.size());
            for (const StaticMeshVertex& vertex : placement.Geometry->Vertices)
                AddVertex(fingerprint, vertex);
            fingerprint.AddU64("index_count", placement.Geometry->Indices.size());
            for (std::uint32_t index : placement.Geometry->Indices)
                fingerprint.AddU32("index", index);
        }
        return fingerprint.Value();
    }

    uint64_t HashFluidSurfaces(std::span<const FluidSurfaceCookInput> surfaces)
    {
        CookFingerprint fingerprint("fluid_surfaces", 2);
        fingerprint.AddU64("surface_count", surfaces.size());
        for (const auto& [entity, surface] : surfaces)
        {
            fingerprint.AddU32("entity", entity).AddFloat("cell", surface.Cell);
            AddMat4(fingerprint, "to_world", surface.ToWorld.ToMat4());
            AddVec3(fingerprint, "up", surface.Up);
            AddFaces(fingerprint, surface.Faces);
        }
        return fingerprint.Value();
    }

    void AddMeshBytes(CookFingerprint& fingerprint, const MeshGeometry& geometry)
    {
        fingerprint.AddU64("vertices", HashBytes64(std::as_bytes(std::span(geometry.Vertices))))
            .AddU64("indices", HashBytes64(std::as_bytes(std::span(geometry.Indices))));
        for (const StaticMeshSection& section : geometry.Sections)
            fingerprint.AddU32("index_offset", section.IndexOffset).AddU32("index_count", section.IndexCount);
    }

    // Nothing for a level without decals, whose cook they leave as it was.
    void AddPlacedDecals(CookFingerprint& document, const DecalCookInput& input)
    {
        if (input.Decals.empty())
            return;
        CookFingerprint fingerprint("placed_decals", 1);
        fingerprint.AddU64("decal_count", input.Decals.size());
        for (const PlacedDecal& decal : input.Decals)
        {
            const DecalPlacement& placement = decal.Placement;
            const auto onlyOn = std::ranges::find(input.Meshes, placement.OnlyOnMesh,
                                                  [](const DecalMesh& mesh) { return mesh.Receiver.PlacedMesh; });
            fingerprint.AddString("material", decal.Material.Path)
                .AddU32("order", static_cast<std::uint32_t>(placement.Order))
                .AddU64("only_on", static_cast<std::uint64_t>(onlyOn - input.Meshes.begin()));
            AddVec3(fingerprint, "center", placement.Box.Center);
            AddQuat(fingerprint, "rotation", placement.Box.Rotation);
            AddVec3(fingerprint, "size", placement.Box.Size);
            fingerprint.AddFloat("largest_facing_angle", placement.Box.LargestFacingAngle);
        }
        for (const DecalMesh& mesh : input.Meshes)
        {
            fingerprint.AddU32("entity", mesh.SceneEntityIndex)
                .AddU32("sections", mesh.Receiver.Sections)
                .AddBool("stands_still", !mesh.Receiver.MovedByPhysics);
            AddVec3(fingerprint, "position", mesh.Receiver.ToWorld.Position);
            AddQuat(fingerprint, "rotation", mesh.Receiver.ToWorld.Rotation);
            AddVec3(fingerprint, "scale", mesh.Receiver.ToWorld.Scale);
            AddMeshBytes(fingerprint, *mesh.Geometry);
        }
        for (const std::string& material : input.BrushMaterialsThatTakeNoDecals)
            fingerprint.AddString("without_decals", material);
        document.AddDependency("placed_decals", fingerprint.Value());
    }

    void AddApertureFrame(CookFingerprint& fingerprint, std::string_view field,
                          const ApertureFrame& frame)
    {
        AddVec3(fingerprint, std::string(field) + ".origin", frame.Origin);
        AddVec3(fingerprint, std::string(field) + ".normal", frame.Normal);
        AddVec3(fingerprint, std::string(field) + ".right", frame.Right);
        AddVec3(fingerprint, std::string(field) + ".up", frame.Up);
        AddVec2(fingerprint, std::string(field) + ".half_extents", frame.HalfExtents);
    }

    void AddLinkedHaloFrames(CookFingerprint& fingerprint, const LinkedBakeHalo& halo)
    {
        fingerprint.AddU64("link", halo.Link.Value).AddU32("direction", halo.Direction);
        AddApertureFrame(fingerprint, "destination", halo.Destination);
        AddApertureFrame(fingerprint, "source", halo.Source);
    }

    std::uint64_t HashLinkedLightmap(std::span<const LinkedBakeHalo* const> halos)
    {
        CookFingerprint fingerprint("linked_lightmap", 1);
        for (const LinkedBakeHalo* halo : halos)
        {
            if (halo->DirectLights.empty())
                continue;
            AddLinkedHaloFrames(fingerprint, *halo);
            fingerprint.AddU64("triangles", halo->LightmapTriangleHash)
                .AddDependency("lights", HashDirectLights(halo->DirectLights));
        }
        return fingerprint.Value();
    }

    std::uint64_t HashLinkedProbes(std::span<const LinkedBakeHalo* const> halos)
    {
        CookFingerprint fingerprint("linked_probes", 1);
        for (const LinkedBakeHalo* halo : halos)
        {
            if (!halo->FeedsProbes)
                continue;
            AddLinkedHaloFrames(fingerprint, *halo);
            fingerprint.AddU64("triangles", halo->ProbeTriangleHash)
                .AddDependency("lights", HashDirectLights(halo->BounceLights))
                .AddU64("further_aperture_count", halo->FurtherApertures.size());
            for (const ApertureFrame& frame : halo->FurtherApertures)
                AddApertureFrame(fingerprint, "further_aperture", frame);
        }
        return fingerprint.Value();
    }

    uint64_t HashProbeVolumes(std::span<const ProbeVolumeInput> volumes)
    {
        CookFingerprint fingerprint("probe_volumes", 2);
        fingerprint.AddU64("volume_count", volumes.size());
        for (const ProbeVolumeInput& volume : volumes)
        {
            AddVec3(fingerprint, "origin", volume.Grid.Origin);
            fingerprint.AddFloat("cell_size", volume.Grid.CellSize)
                .AddU32("dims_x", volume.Grid.DimsX)
                .AddU32("dims_y", volume.Grid.DimsY)
                .AddU32("dims_z", volume.Grid.DimsZ)
                .AddI32("priority", volume.Priority);
        }
        return fingerprint.Value();
    }
    std::uint64_t HashNavigationInputs(const DocumentCookSnapshot& snapshot)
    {
        CookFingerprint fingerprint("navigation_inputs", 1);
        fingerprint.AddBool("has_settings", snapshot.Navigation.has_value())
            .AddU64("collection_diagnostics", snapshot.NavigationDiagnostics.size());
        if (!snapshot.Navigation.has_value())
            return fingerprint.Value();
        for (const NavigationProfileSetting& profile : snapshot.Navigation->Profiles)
            fingerprint.AddString("profile", profile.Name)
                .AddFloat("radius", profile.Build.Radius)
                .AddFloat("height", profile.Build.Height)
                .AddFloat("max_slope_degrees", profile.Build.MaxSlopeDegrees)
                .AddFloat("max_climb", profile.Build.MaxClimb)
                .AddFloat("cell_size", profile.Build.CellSize)
                .AddFloat("cell_height", profile.Build.CellHeight)
                .AddU32("tile_cells", profile.Build.TileCells);
        for (const std::string& area : snapshot.Navigation->Areas)
            fingerprint.AddString("area", area);
        const auto addLink = [&fingerprint](std::string_view key, const NavLinkRecord& link) {
            fingerprint.AddU64(key, link.Id.Value)
                .AddString("traversal", link.Traversal)
                .AddU32("directions", link.Directions)
                .AddFloat("base_cost", link.BaseCost)
                .AddFloat("entry_radius", link.EntryRadius);
            AddVec3(fingerprint, "entry", link.Entry);
            AddVec3(fingerprint, "exit", link.Exit);
            fingerprint.AddU32("anchored", link.Anchored ? 1u : 0u);
            AddVec3(fingerprint, "anchor", link.Anchor);
        };
        for (const NavLinkRecord& link : snapshot.NavLinks)
            addLink("link", link);
        // Only a same-zone world link reaches here, so only its edits restale navigation.
        for (const NavLinkRecord& link : snapshot.WorldLinkNavLinks)
            addLink("world_link", link);
        return fingerprint.Value();
    }

    // The triangles and what they are made of, not the materials they are drawn with.
    // 0 for a cook that bakes none.
    std::uint64_t HashAcoustics(const DocumentCookSnapshot& snapshot, std::uint32_t formatVersion)
    {
        if (!snapshot.Acoustics.has_value())
            return 0;
        const AcousticCookInput& input = *snapshot.Acoustics;
        const StaticCollisionGeometry& solid = input.Solid;
        CookFingerprint fingerprint("acoustics", 1);
        fingerprint.AddU32("sacoustic", formatVersion)
            .AddFloat("smallest_cell", input.Params.SmallestCell)
            .AddU32("max_cells", input.Params.MaxCells)
            .AddU32("max_nodes", input.Params.MaxNodes)
            .AddU64("positions", HashBytes64(std::as_bytes(std::span(solid.Positions))))
            .AddU64("indices", HashBytes64(std::as_bytes(std::span(solid.Indices))))
            .AddU64("triangle_surfaces", HashBytes64(std::as_bytes(std::span(solid.TriangleSurfaces))))
            .AddU64("neighbour_solids", HashBytes64(std::as_bytes(std::span(input.NeighbourSolids))));
        AddVec3(fingerprint, "zone_min", input.Zone.Min);
        AddVec3(fingerprint, "zone_max", input.Zone.Max);
        for (const std::string& surface : solid.Surfaces)
            fingerprint.AddString("surface", surface);
        if (!input.Partings.empty())
            fingerprint.AddU64("partings", HashBytes64(std::as_bytes(std::span(input.Partings))));
        return fingerprint.Value();
    }

    std::uint64_t HashFormatVersions(const CookedFormatVersions& formats)
    {
        CookFingerprint fingerprint("format_versions", 1);
        fingerprint.AddU32("smap", formats.Scene)
            .AddU32("smesh", formats.Mesh)
            .AddU32("stex", formats.Texture)
            .AddU32("scol", formats.Collision)
            .AddU32("scol_backend", formats.CollisionBackend)
            .AddU32("sprobe", formats.Probes)
            .AddU32("snav", formats.Navigation)
            .AddU32("sacoustic", formats.Acoustics);
        return fingerprint.Value();
    }

    std::uint64_t HashComponentSchemas(const DocumentCookSnapshot& snapshot,
                                       const ComponentSerializerRegistry& serializers)
    {
        std::set<std::string_view> keys;
        if (const JsonValue* entities = snapshot.PassthroughScene.Find("entities");
            entities != nullptr && entities->IsArray())
            for (const JsonValue& entity : entities->AsArray())
                if (const JsonValue* components = entity.Find("components");
                    components != nullptr && components->IsObject())
                    for (const auto& [key, payload] : components->AsObject())
                        keys.insert(key);
        if (!snapshot.Brushes.Render.empty())
            keys.insert(CellEntityComponentKeys().begin(), CellEntityComponentKeys().end());
        // Any document may place one, baked by this cook or kept from an earlier one.
        keys.insert(TypeSchema<ZoneLightmapComponent>::Name);

        CookFingerprint fingerprint("component_schemas", 1);
        for (std::string_view key : keys)
            if (const IComponentSerializer* serializer = serializers.FindByJsonKey(key))
                fingerprint.AddU64(key, ComponentSchemaFingerprint(*serializer));
        return fingerprint.Value();
    }
} // namespace

DocumentCookFingerprints ComputeDocumentCookFingerprints(
    const DocumentCookSnapshot& snapshot,
    const ComponentSerializerRegistry& serializers,
    double cellSize,
    std::span<const ProbeHaloZone* const> reachableHalo,
    std::span<const LinkedBakeHalo* const> linkedHalos,
    const CookedFormatVersions& formats)
{
    const LightingCookParams& lightmapParams = snapshot.Lighting;
    const std::vector<CookBrushGeometry>& brushes = snapshot.Brushes.Render;
    const std::vector<BakeDirectLight>& bakeLights = snapshot.BakeLights;
    const bool linkedLightmap = std::ranges::any_of(
        linkedHalos, [](const LinkedBakeHalo* halo) { return !halo->DirectLights.empty(); });
    const bool linkedProbes = std::ranges::any_of(
        linkedHalos, [](const LinkedBakeHalo* halo) { return halo->FeedsProbes; });
    const std::vector<BakeDirectLight>& bounceLights = snapshot.BounceLights;
    const std::vector<ProbeVolumeInput>& probeVolumes = snapshot.ProbeVolumes;

    DocumentCookFingerprints fp;
    fp.Brush = HashBrushInputs(brushes, cellSize);

    fp.Placements = HashPlacements(snapshot.Placements);

    CookFingerprint lightmapSurfaceIdentity("lightmap_surfaces", 1);
    lightmapSurfaceIdentity.AddDependency("brush_cells", fp.Brush)
        .AddDependency("placements", fp.Placements)
        .AddFloat("luxel_size", lightmapParams.LuxelSize)
        .AddU32("max_atlas_size", lightmapParams.MaxAtlasSize)
        .AddFloat("cone_degrees", lightmapParams.ConeDegrees);
    fp.LightmapSurfaces = lightmapSurfaceIdentity.Value();

    CookFingerprint occlusionIdentity("occlusion_geometry", 1);
    occlusionIdentity.AddDependency("brush_cells", fp.Brush)
        .AddDependency("placements", fp.Placements)
        .AddU64("reachable_halo_count", reachableHalo.size());
    for (const ProbeHaloZone* zone : reachableHalo)
        occlusionIdentity.AddU64("reachable_halo", zone->ContentHash);
    AddDecalMaterials(occlusionIdentity, snapshot.BrushFaceDecalMaterialPaths);
    fp.Occlusion = occlusionIdentity.Value();

    CookFingerprint directIdentity("direct_lightmap", 1);
    directIdentity.AddU32("stex", formats.Texture)
        .AddDependency("lightmap_surfaces", fp.LightmapSurfaces)
        .AddDependency("occlusion_geometry", fp.Occlusion)
        .AddDependency("direct_lights", HashDirectLights(bakeLights))
        .AddFloat("diffuse_wrap", lightmapParams.Shading.DiffuseWrap)
        .AddFloat("normal_offset", lightmapParams.Shading.NormalOffset);
    if (linkedLightmap)
        directIdentity.AddDependency("linked_lightmap", HashLinkedLightmap(linkedHalos));
    fp.Direct = directIdentity.Value();

    // AO's mechanical inputs are the surface samples and the occlusion geometry,
    // not the direct-light texture: changing a light must not restale AO, and
    // changing an AO parameter must not restale direct. normal_offset folds in
    // because it lifts both the AO ray origin and the sample map's buried probe.
    CookFingerprint aoIdentity("ambient_occlusion", 2);
    aoIdentity.AddU32("stex", formats.Texture)
        .AddDependency("lightmap_surfaces", fp.LightmapSurfaces)
        .AddDependency("occlusion_geometry", fp.Occlusion)
        .AddFloat("max_distance", lightmapParams.Ao.MaxDistance)
        .AddU32("ray_count", lightmapParams.Ao.RayCount)
        .AddFloat("normal_offset", lightmapParams.Shading.NormalOffset);
    fp.Ao = aoIdentity.Value();

    CookFingerprint probeIdentity("irradiance_probes", 1);
    probeIdentity.AddU32("sprobe", formats.Probes)
        .AddDependency("occlusion_geometry", fp.Occlusion)
        .AddDependency("bounce_lights", HashDirectLights(bounceLights))
        .AddDependency("probe_volumes", HashProbeVolumes(probeVolumes))
        .AddFloat("bounce_albedo", lightmapParams.Probe.BounceAlbedo)
        .AddFloat("max_ray_distance", lightmapParams.Probe.MaxRayDistance)
        .AddFloat("classify_ray_distance", lightmapParams.Probe.ClassifyRayDistance)
        .AddFloat("classify_backface_ratio", lightmapParams.Probe.ClassifyBackfaceRatio)
        .AddFloat("diffuse_wrap", lightmapParams.Shading.DiffuseWrap)
        .AddFloat("normal_offset", lightmapParams.Shading.NormalOffset)
        .AddU32("ray_count", lightmapParams.ProbeRayCount);
    AddVec3(probeIdentity, "sky", lightmapParams.Probe.SkyColor);
    AddVec3(probeIdentity, "ground", lightmapParams.Probe.GroundColor);
    if (linkedProbes)
        probeIdentity.AddDependency("linked_probes", HashLinkedProbes(linkedHalos));
    fp.Probe = probeIdentity.Value();

    fp.Acoustics = HashAcoustics(snapshot, formats.Acoustics);

    CookFingerprint documentFingerprint("document_cook", 15);
    documentFingerprint.AddDependency("format_versions", HashFormatVersions(formats))
        .AddDependency("component_schemas", HashComponentSchemas(snapshot, serializers))
        .AddDependency("brush_cells", fp.Brush)
        .AddDependency("placements", fp.Placements)
        .AddDependency("direct_lights", HashDirectLights(bakeLights))
        .AddU64("passthrough_scene",
                HashBytes64(JsonStringify(snapshot.PassthroughScene, false)))
        .AddU64("presentation",
                HashBytes64(JsonStringify(WritePresentationSettingsLayer(snapshot.Presentation), false)));
    // Collision and navigation read their own brushes only where some brush does
    // not collide as it is drawn; otherwise brush_cells covers them.
    if (snapshot.Brushes.Collision.has_value())
        documentFingerprint.AddDependency("collision_brushes", HashBrushInputs(*snapshot.Brushes.Collision, cellSize));
    AddDecalMaterials(documentFingerprint, snapshot.BrushFaceDecalMaterialPaths);
    for (const auto& [material, surface] : snapshot.Surfaces)
        documentFingerprint.AddString("surface_material", material).AddString("surface", surface);
    if (!snapshot.FluidSurfaces.empty())
        documentFingerprint.AddDependency("fluid_surfaces", HashFluidSurfaces(snapshot.FluidSurfaces));
    AddPlacedDecals(documentFingerprint, snapshot.Decals);
    if (BakesLightmap(snapshot))
    {
        documentFingerprint.AddFloat("diffuse_wrap", lightmapParams.Shading.DiffuseWrap)
            .AddFloat("normal_offset", lightmapParams.Shading.NormalOffset)
            .AddFloat("luxel_size", lightmapParams.LuxelSize)
            .AddU32("max_atlas_size", lightmapParams.MaxAtlasSize)
            .AddFloat("cone_degrees", lightmapParams.ConeDegrees)
            .AddBool("ao_enabled", lightmapParams.Ao.Enabled);
        if (lightmapParams.Ao.Enabled)
            documentFingerprint.AddFloat("ao_max_distance", lightmapParams.Ao.MaxDistance)
                .AddU32("ao_ray_count", lightmapParams.Ao.RayCount);
    }
    documentFingerprint.AddU64("reachable_halo_count", reachableHalo.size());
    for (const ProbeHaloZone* zone : reachableHalo)
        documentFingerprint.AddU64("reachable_halo", zone->ContentHash);
    if (!probeVolumes.empty())
    {
        documentFingerprint.AddDependency("bounce_lights", HashDirectLights(bounceLights))
            .AddDependency("probe_volumes", HashProbeVolumes(probeVolumes))
            .AddFloat("probe_bounce_albedo", lightmapParams.Probe.BounceAlbedo);
        AddVec3(documentFingerprint, "probe_sky", lightmapParams.Probe.SkyColor);
        AddVec3(documentFingerprint, "probe_ground", lightmapParams.Probe.GroundColor);
        documentFingerprint.AddFloat("probe_max_ray_distance",
                                     lightmapParams.Probe.MaxRayDistance)
            .AddFloat("probe_classify_ray_distance",
                      lightmapParams.Probe.ClassifyRayDistance)
            .AddFloat("probe_classify_backface_ratio",
                      lightmapParams.Probe.ClassifyBackfaceRatio)
            .AddFloat("probe_diffuse_wrap", lightmapParams.Shading.DiffuseWrap)
            .AddFloat("probe_normal_offset", lightmapParams.Shading.NormalOffset)
            .AddU32("probe_ray_count", lightmapParams.ProbeRayCount);
    }
    if (linkedLightmap)
        documentFingerprint.AddDependency("linked_lightmap", HashLinkedLightmap(linkedHalos));
    if (linkedProbes && !probeVolumes.empty())
        documentFingerprint.AddDependency("linked_probes", HashLinkedProbes(linkedHalos));
    // Navigation links are stripped from the passthrough scene, so they and the
    // settings they cook against fold in separately.
    documentFingerprint.AddDependency("navigation", HashNavigationInputs(snapshot));
    if (fp.Acoustics != 0)
        documentFingerprint.AddDependency("acoustics", fp.Acoustics);
    fp.Document = documentFingerprint.Value();

    return fp;
}

std::uint64_t DocumentCookStepFingerprint(const DocumentCookFingerprints& fingerprints,
                                          std::string_view stepId)
{
    if (stepId == DocumentCookStepIds::BrushCells)
        return fingerprints.Brush;
    if (stepId == DocumentCookStepIds::LightmapSurfaces)
        return fingerprints.LightmapSurfaces;
    if (stepId == DocumentCookStepIds::OcclusionGeometry)
        return fingerprints.Occlusion;
    if (stepId == CookStepIds::DirectLightmap)
        return fingerprints.Direct;
    if (stepId == CookStepIds::AmbientOcclusion)
        return fingerprints.Ao;
    if (stepId == CookStepIds::IrradianceProbes)
        return fingerprints.Probe;
    if (stepId == CookStepIds::Acoustics)
        return fingerprints.Acoustics;
    return 0;
}
