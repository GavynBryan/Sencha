#include "DecalCookInput.h"

#include "BrushCookInput.h"
#include "CookSourceFiles.h"
#include "DecalComponent.h"
#include "EditorDocument.h"
#include "EntityLabel.h"
#include "PlacedComponents.h"
#include "PlacedMeshes.h"
#include "SectionsByMaterial.h"

#include <assets/cook/CookDiagnostic.h>
#include <assets/runtime/RuntimeAssets.h>
#include <physics/components/CharacterController.h>
#include <physics/components/RigidBody.h>
#include <render/MaterialShaderCatalog.h>
#include <world/registry/Registry.h>

#include <format>
#include <map>
#include <utility>

namespace
{
    std::vector<EntityId> VisibleDecalsOf(const EditorDocument& document)
    {
        std::vector<EntityId> decals;
        ForEachPlacedComponent<Decal>(document, [&](EntityId entity, const Decal&, const Transform3f&) {
            if (document.GetScene().IsEntityEffectivelyVisible(entity))
                decals.push_back(entity);
        });
        return decals;
    }

    // A material that cannot be read is drawn opaque, so it takes decals. A shader with a vertex stage of its own
    // may move the surface away from a decal cut by the cook, so it takes none.
    bool TakesDecals(const MaterialDescription* material, const MaterialShaderCatalog& shaders)
    {
        if (material == nullptr)
            return true;
        const MaterialShaderType* shader = shaders.Get(shaders.Find(material->Shader));
        const bool mayMoveTheMesh = shader != nullptr && !shader->VertexSpirv.empty();
        return material->AlphaMode == MaterialAlphaMode::Opaque && !mayMoveTheMesh;
    }

    // Whether physics moves the entity or anything it hangs from.
    bool IsMovedByPhysics(const EditorDocument& document, EntityId entity)
    {
        const World& world = document.GetRegistry().Components;
        for (; entity.IsValid(); entity = document.GetScene().GetParent(entity))
        {
            const RigidBody* body = world.TryGetIfRegistered<RigidBody>(entity);
            if ((body != nullptr && body->Motion != BodyMotion::Static)
                || world.TryGetIfRegistered<CharacterController>(entity) != nullptr)
                return true;
        }
        return false;
    }

    EntityId NearestAncestorWithMesh(const EditorDocument& document, EntityId entity)
    {
        const World& world = document.GetRegistry().Components;
        EntityId above = document.GetScene().GetParent(entity);
        while (above.IsValid() && world.TryGetIfRegistered<StaticMeshComponent>(above) == nullptr)
            above = document.GetScene().GetParent(above);
        return above;
    }

    // Why a decal has no picture to lay or no box to lay it in; empty when it has both.
    std::string WhyNoPicture(const PlacedDecal& decal, CookSourceFiles& files)
    {
        if (decal.Material.Path.empty())
            return "names no material";
        const MaterialDescription* material = files.FindMaterial(decal.Material);
        if (material == nullptr)
            return std::format("names {}, which cannot be read from this project's content", decal.Material.Path);
        if (material->AlphaMode != MaterialAlphaMode::Decal)
            return std::format("names {}, whose alpha mode is not decal", decal.Material.Path);
        if (!(decal.Box.Size.X > 0.0f && decal.Box.Size.Y > 0.0f && decal.Box.Size.Z > 0.0f))
            return "has no width, no height or no depth";
        return {};
    }

    // The placed meshes a decal may lie on, and which of them an entity draws.
    struct DecalMeshes
    {
        std::vector<DecalMesh> Meshes;
        std::map<EntityId, std::size_t> OfEntity;
    };

    template <typename TakesNoneFn>
    DecalMeshes DecalMeshesOf(const EditorDocument& document, std::span<const PlacedMesh> placed,
                              const std::unordered_map<EntityIndex, std::uint32_t>& sceneIndices,
                              const TakesNoneFn& takesNone)
    {
        DecalMeshes meshes;
        for (const PlacedMesh& mesh : placed)
        {
            const auto index = sceneIndices.find(mesh.Entity.Index);
            if (index == sceneIndices.end())
                continue;
            const std::uint32_t drawn = mesh.Component.Visible ? mesh.Component.SectionMask : 0;
            meshes.OfEntity.emplace(mesh.Entity, meshes.Meshes.size());
            meshes.Meshes.push_back({ .SceneEntityIndex = index->second,
                                      .ToWorld = mesh.ToWorld,
                                      .Geometry = mesh.Geometry,
                                      .Sections =
                                          drawn & SectionsWithout(*mesh.Geometry, mesh.SlotMaterials, takesNone),
                                      .StandsStill = !IsMovedByPhysics(document, mesh.Entity) });
        }
        return meshes;
    }

    // Keeps a decal to the mesh it hangs from, if it hangs from one. Returns why it can lie on nothing, or empty.
    std::string KeepToAncestorsMesh(const EditorDocument& document, EntityId entity, const DecalMeshes& meshes,
                             PlacedDecal& decal)
    {
        const EntityId above = NearestAncestorWithMesh(document, entity);
        if (!above.IsValid())
            return IsMovedByPhysics(document, entity)
                ? "hangs from something that moves and draws no mesh; parent it to the mesh it lies on"
                : "";
        const auto mesh = meshes.OfEntity.find(above);
        if (mesh == meshes.OfEntity.end())
            return std::format("hangs from {}, whose mesh cannot be read", EntityLabel(document, above));
        decal.OnlyOnMesh = mesh->second;
        return {};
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
    const std::vector<EntityId> entities = VisibleDecalsOf(document);
    if (assets == nullptr || entities.empty())
        return {};

    DecalCookInput input;
    const auto takesNone = [&](const AssetRef& material) {
        return !TakesDecals(files.FindMaterial(material), assets->Materials.Shaders());
    };
    for (const CookBrushGeometry& brush : brushes)
        for (const CookFace& face : brush.Faces)
            if (takesNone(face.Material))
                input.BrushMaterialsThatTakeNoDecals.insert(face.Material.Path);

    DecalMeshes meshes = DecalMeshesOf(document, placed, sceneIndices, takesNone);
    for (const EntityId entity : entities)
    {
        const Decal& authored = *document.GetRegistry().Components.TryGet<Decal>(entity);
        const std::string_view material =
            assets->Assets.GetPathForLease(AssetType::Material, authored.Material.ToToken());
        PlacedDecal decal{ .Label = EntityLabel(document, entity),
                           .Material = AssetRef{ AssetType::Material, std::string(material) },
                           .Box = DecalBoxOf(authored, *document.GetScene().TryGetWorldTransform(entity)),
                           .Order = authored.Order,
                           .OnlyOnMesh = {} };
        std::string whyNot = WhyNoPicture(decal, files);
        if (whyNot.empty())
            whyNot = KeepToAncestorsMesh(document, entity, meshes, decal);
        if (whyNot.empty())
            input.Decals.push_back(std::move(decal));
        else
            diagnostics.push_back({ .Severity = CookDiagnosticSeverity::Warning,
                                    .Rule = "decal.left_out",
                                    .Message = std::format("{} is left out: it {}", decal.Label, whyNot) });
    }
    input.Meshes = std::move(meshes.Meshes);
    return input;
}
