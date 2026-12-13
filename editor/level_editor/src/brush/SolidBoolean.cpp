#include "SolidBoolean.h"

#include "BrushTessellation.h"

#include <manifold/manifold.h>

#include <algorithm>
#include <cstddef>
#include <optional>

namespace
{
    // An input's triangles, each tagged with the face it came from, under an
    // original id reserved for it so the result's runs name the input back.
    manifold::MeshGL64 ToMesh(const SolidInput& input, std::uint32_t originalId)
    {
        manifold::MeshGL64 mesh;
        mesh.numProp = 3;
        mesh.vertProperties.reserve(input.Positions.size() * 3);
        for (const Vec3dd& p : input.Positions)
        {
            mesh.vertProperties.push_back(p.X);
            mesh.vertProperties.push_back(p.Y);
            mesh.vertProperties.push_back(p.Z);
        }
        std::vector<std::array<std::uint32_t, 3>> triangles;
        for (std::uint32_t f = 0; f < input.Mesh->Faces.size(); ++f)
        {
            const BrushFace& face = input.Mesh->Faces[f];
            BrushTriangulateFace(*input.Mesh, face, BrushCollinearVertices::Keep, triangles);
            for (const std::array<std::uint32_t, 3>& tri : triangles)
            {
                for (int k = 0; k < 3; ++k)
                    mesh.triVerts.push_back(face.Loop[tri[input.Inward ? 2 - k : k]]);
                mesh.faceID.push_back(f);
            }
        }
        mesh.runOriginalID = { originalId };
        mesh.runIndex = { 0, static_cast<std::uint64_t>(mesh.triVerts.size()) };
        return mesh;
    }

    struct Solids
    {
        std::vector<manifold::Manifold> Manifolds;
        std::uint32_t                   FirstId = 0;
    };

    // Every input as a solid, or the status naming the first that is not one.
    std::optional<Solids> ToSolids(std::span<const SolidInput* const> inputs, std::uint64_t maxTriangles,
                                   SolidBooleanResult& failure)
    {
        Solids solids;
        solids.FirstId = manifold::Manifold::ReserveIDs(static_cast<std::uint32_t>(inputs.size()));
        std::vector<manifold::MeshGL64> meshes;
        std::uint64_t triangles = 0;
        for (std::uint32_t i = 0; i < inputs.size(); ++i)
        {
            if (inputs[i]->Mesh == nullptr || inputs[i]->Positions.size() != inputs[i]->Mesh->Vertices.size())
            {
                failure.Status = SolidBooleanStatus::NotClosed;
                failure.FailedInput = i;
                return std::nullopt;
            }
            meshes.push_back(ToMesh(*inputs[i], solids.FirstId + i));
            triangles += meshes.back().NumTri();
        }
        if (triangles > maxTriangles)
        {
            failure.Status = SolidBooleanStatus::OverBudget;
            return std::nullopt;
        }
        for (std::uint32_t i = 0; i < inputs.size(); ++i)
        {
            manifold::Manifold solid(meshes[i]);
            if (solid.Status() != manifold::Manifold::Error::NoError)
            {
                failure.Status = SolidBooleanStatus::NotClosed;
                failure.FailedInput = i;
                return std::nullopt;
            }
            if (!(solid.Volume() > 0.0))
            {
                failure.Status = SolidBooleanStatus::NoVolume;
                failure.FailedInput = i;
                return std::nullopt;
            }
            solids.Manifolds.push_back(std::move(solid));
        }
        return solids;
    }

    // The first `united` inputs added together, then every later one taken away.
    SolidBooleanResult Evaluate(std::span<const SolidInput* const> inputs, std::size_t united,
                                std::uint64_t maxTriangles)
    {
        SolidBooleanResult result;
        std::optional<Solids> solids = ToSolids(inputs, maxTriangles, result);
        if (!solids.has_value())
            return result;

        const std::vector<manifold::Manifold>& all = solids->Manifolds;
        std::vector<manifold::Manifold> kept(all.begin(), all.begin() + static_cast<std::ptrdiff_t>(united));
        manifold::Manifold combined = kept.size() == 1 ? kept.front()
                                                       : manifold::Manifold::BatchBoolean(kept, manifold::OpType::Add);
        if (all.size() > united)
        {
            std::vector<manifold::Manifold> subtraction{ combined };
            subtraction.insert(subtraction.end(), all.begin() + static_cast<std::ptrdiff_t>(united), all.end());
            combined = manifold::Manifold::BatchBoolean(subtraction, manifold::OpType::Subtract);
        }
        if (combined.Status() != manifold::Manifold::Error::NoError)
        {
            result.Status = SolidBooleanStatus::Rejected;
            return result;
        }

        const manifold::MeshGL64 mesh = combined.GetMeshGL64();
        const std::size_t vertexCount = mesh.NumVert();
        std::vector<std::uint32_t> canonical(vertexCount);
        for (std::size_t v = 0; v < vertexCount; ++v)
            canonical[v] = static_cast<std::uint32_t>(v);
        for (std::size_t i = 0; i < mesh.mergeFromVert.size(); ++i)
            canonical[mesh.mergeFromVert[i]] = static_cast<std::uint32_t>(mesh.mergeToVert[i]);

        SolidTriangles& out = result.Boundary;
        out.Positions.reserve(vertexCount);
        for (std::size_t v = 0; v < vertexCount; ++v)
        {
            const std::size_t at = v * mesh.numProp;
            out.Positions.push_back(Vec3dd{ mesh.vertProperties[at], mesh.vertProperties[at + 1],
                                            mesh.vertProperties[at + 2] });
        }
        for (std::size_t run = 0; run < mesh.NumRun(); ++run)
        {
            const std::uint32_t input = mesh.runOriginalID[run] - solids->FirstId;
            for (std::size_t t = mesh.runIndex[run] / 3; t < mesh.runIndex[run + 1] / 3; ++t)
            {
                out.Triangles.push_back({ canonical[mesh.triVerts[3 * t]], canonical[mesh.triVerts[3 * t + 1]],
                                          canonical[mesh.triVerts[3 * t + 2]] });
                out.Input.push_back(input);
                out.Face.push_back(static_cast<std::uint32_t>(mesh.faceID[t]));
            }
        }
        return result;
    }
}

SolidBooleanResult CombineSolids(std::span<const SolidInput> united, std::span<const SolidInput> removed,
                                 std::uint64_t maxTriangles)
{
    if (united.empty())
        return {};
    std::vector<const SolidInput*> inputs;
    inputs.reserve(united.size() + removed.size());
    for (const SolidInput& solid : united)
        inputs.push_back(&solid);
    for (const SolidInput& solid : removed)
        inputs.push_back(&solid);
    return Evaluate(inputs, united.size(), maxTriangles);
}
