#include "DecalCookInput.h"

#include "BrushCookInput.h"
#include "CookSourceFiles.h"
#include "document/EditorDocument.h"
#include "document/EntityLabel.h"
#include "document/PlacedMeshes.h"

#include <assets/cook/CookDiagnostic.h>
#include <assets/runtime/RuntimeAssets.h>
#include <physics/MovedByPhysics.h>
#include <render/MaterialShaderCatalog.h>
#include <render/SectionsByMaterial.h>
#include <render/TakesDecals.h>
#include <world/registry/Registry.h>

#include <algorithm>
#include <format>
#include <optional>

namespace
{
    std::optional<MaterialAlphaMode> AlphaModeOf(const MaterialDescription* material)
    {
        return material != nullptr ? std::optional(material->AlphaMode) : std::nullopt;
    }

    std::string Explain(DecalFault fault, const AssetRef& material)
    {
        switch (fault)
        {
            case DecalFault::None: break;
            case DecalFault::NoMaterial: return "names no material";
            case DecalFault::MaterialUnreadable:
                return std::format("names {}, which cannot be read from this project's content", material.Path);
            case DecalFault::MaterialNotADecal:
                return std::format("names {}, whose alpha mode is not decal", material.Path);
            case DecalFault::EmptyBox: return "has no width, no height or no depth";
            case DecalFault::MovesWithoutAMesh:
                return "hangs from something that moves and draws no mesh; parent it to the mesh it lies on";
        }
        return {};
    }

    template <typename TakesNoneFn>
    std::vector<DecalMesh> DecalMeshesOf(const EditorDocument& document, std::span<const PlacedMesh> placed,
                                         const std::unordered_map<EntityIndex, std::uint32_t>& sceneIndices,
                                         const TakesNoneFn& takesNone)
    {
        std::vector<DecalMesh> meshes;
        for (const PlacedMesh& mesh : placed)
        {
            const auto index = sceneIndices.find(mesh.Entity.Index);
            if (index == sceneIndices.end())
                continue;
            const std::uint32_t drawn = mesh.Component.Visible ? mesh.Component.SectionMask : 0;
            meshes.push_back(
                { .SceneEntityIndex = index->second,
                  .Geometry = mesh.Geometry,
                  .Receiver = { .LocalBounds = mesh.Geometry->LocalBounds,
                                .ToWorld = mesh.ToWorld,
                                .Sections = drawn & SectionsWithout(*mesh.Geometry, mesh.SlotMaterials, takesNone),
                                .PlacedMesh = mesh.Entity,
                                .MovedByPhysics = IsMovedByPhysics(document.GetRegistry().Components, mesh.Entity) } });
        }
        return meshes;
    }

    bool HasMeshOf(std::span<const DecalMesh> meshes, EntityId entity)
    {
        return std::ranges::any_of(meshes, [&](const DecalMesh& mesh) { return mesh.Receiver.PlacedMesh == entity; });
    }

    // Empty when the decal is cooked.
    std::string WhyLeftOut(const DecalPlacement& decal, const AssetRef& material, const EditorDocument& document,
                           std::span<const DecalMesh> meshes, CookSourceFiles& files)
    {
        const DecalFault fault = FaultOf(decal, AlphaModeOf(files.FindMaterial(material)));
        if (fault == DecalFault::None && decal.OnlyOnMesh.IsValid() && !HasMeshOf(meshes, decal.OnlyOnMesh))
            return std::format("hangs from {}, whose mesh cannot be read", EntityLabel(document, decal.OnlyOnMesh));
        return Explain(fault, material);
    }
}

bool HasDecalsToCook(const EditorDocument& document)
{
    return !VisibleDecalsOf(document).empty();
}

DecalCookInput CollectDecals(const EditorDocument& document, const RuntimeAssets* assets, CookSourceFiles& files,
                             std::span<const PlacedMesh> placed,
                             const std::unordered_map<EntityIndex, std::uint32_t>& sceneIndices,
                             std::span<const CookBrushGeometry> brushes, std::vector<CookDiagnostic>& diagnostics)
{
    const std::vector<DecalPlacement> decals = VisibleDecalsOf(document);
    if (assets == nullptr || decals.empty())
        return {};

    DecalCookInput input;
    const MaterialShaderCatalog& shaders = assets->Materials.Shaders();
    const auto takesNone = [&](const AssetRef& ref) {
        const MaterialDescription* material = files.FindMaterial(ref);
        return !TakesDecals(AlphaModeOf(material),
                            material != nullptr ? shaders.Get(shaders.Find(material->Shader)) : nullptr);
    };
    for (const CookBrushGeometry& brush : brushes)
        for (const CookFace& face : brush.Faces)
            if (takesNone(face.Material))
                input.BrushMaterialsThatTakeNoDecals.insert(face.Material.Path);
    input.Meshes = DecalMeshesOf(document, placed, sceneIndices, takesNone);

    for (const DecalPlacement& decal : decals)
    {
        const std::string_view path = assets->Assets.GetPathForLease(AssetType::Material, decal.Material.ToToken());
        const AssetRef material{ AssetType::Material, std::string(path) };
        const std::string whyNot = WhyLeftOut(decal, material, document, input.Meshes, files);
        if (whyNot.empty())
            input.Decals.push_back({ .Label = EntityLabel(document, decal.Entity),
                                     .Material = material,
                                     .Placement = decal });
        else
            diagnostics.push_back({ .Severity = CookDiagnosticSeverity::Warning,
                                    .Rule = "decal.left_out",
                                    .Message = std::format("{} is left out: it {}",
                                                           EntityLabel(document, decal.Entity), whyNot) });
    }
    return input;
}
