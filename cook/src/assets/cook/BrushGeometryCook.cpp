#include <assets/cook/BrushGeometryCook.h>

#include <assets/cook/MeshCook.h> // GenerateSectionTangents
#include <assets/static_mesh/MeshValidation.h>

#include <cstdint>

namespace
{
    // Material identity for grouping/slotting is the virtual path: two faces share
    // a section iff they resolve to the same material asset.
    bool SameMaterial(const AssetRef& a, const AssetRef& b)
    {
        return a.Path == b.Path;
    }
}

std::vector<AssetRef> CollectMaterialOrder(std::span<const CookFace> faces)
{
    std::vector<AssetRef> order;
    for (const CookFace& face : faces)
    {
        bool seen = false;
        for (const AssetRef& known : order)
        {
            if (SameMaterial(known, face.Material))
            {
                seen = true;
                break;
            }
        }
        if (!seen)
            order.push_back(face.Material);
    }
    return order;
}

bool BakeBrushFacesToStaticMesh(std::span<const CookFace> faces,
                                std::span<const AssetRef> materialOrder,
                                MeshGeometry& out,
                                std::string* error)
{
    out = MeshGeometry{};

    // Every face's material must have a slot, or the section grouping is silently
    // lossy — reject rather than drop geometry.
    for (const CookFace& face : faces)
    {
        bool found = false;
        for (const AssetRef& mat : materialOrder)
        {
            if (SameMaterial(mat, face.Material))
            {
                found = true;
                break;
            }
        }
        if (!found)
        {
            if (error)
                *error = "BakeBrushFacesToStaticMesh: face material '" + face.Material.Path
                    + "' is absent from the material order";
            return false;
        }
    }

    for (std::uint32_t slot = 0; slot < materialOrder.size(); ++slot)
    {
        const AssetRef& material = materialOrder[slot];

        // Gather this material's triangles into a de-indexed run.
        std::vector<StaticMeshVertex> vertices;
        for (const CookFace& face : faces)
        {
            if (!SameMaterial(face.Material, material))
                continue;
            vertices.insert(vertices.end(), face.Triangles.begin(), face.Triangles.end());
        }
        if (vertices.empty())
            continue; // a slotted-but-unused material contributes no section

        std::vector<std::uint32_t> indices(vertices.size());
        for (std::uint32_t i = 0; i < indices.size(); ++i)
            indices[i] = i;

        // MikkTSpace tangents from the baked UVs; this also welds exact-duplicate
        // vertices, so the section's stream is indexed, not a raw triangle soup.
        if (!GenerateSectionTangents(vertices, indices, error))
            return false;

        AppendMeshSection(out, vertices, indices, slot);
    }

    RecomputeMeshBounds(out);
    return true;
}
