#include <physics/CollisionShapeCache.h>

#include "CollisionShapeCacheImpl.h"
#include "JoltStartup.h"
#include "PhysicsWorldImpl.h"
#include "SurfaceMaterial.h"
#include "TriangleMeshShape.h"

#include <sstream>
#include <string>

#include <Jolt/Core/StreamWrapper.h>

namespace
{
CollisionShapeCache::MeshBuild BuiltFrom(CollisionShapeCacheImpl& shapes, JPH::MeshShapeSettings& settings)
{
    settings.mPerTriangleUserData = true;
    if (settings.mIndexedTriangles.empty())
        return { .Status = CollisionShapeCache::MeshBuildStatus::NoTriangles };
    const JPH::Shape::ShapeResult result = settings.Create();
    if (result.HasError() || !result.IsValid())
        return {};
    return { .Shape = shapes.Add(result.Get()), .Status = CollisionShapeCache::MeshBuildStatus::Built };
}
} // namespace

CollisionShapeCache::CollisionShapeCache()
    : Impl(std::make_unique<CollisionShapeCacheImpl>())
{
}

CollisionShapeCache::~CollisionShapeCache() = default;
CollisionShapeCache::CollisionShapeCache(CollisionShapeCache&&) noexcept = default;
CollisionShapeCache& CollisionShapeCache::operator=(CollisionShapeCache&&) noexcept = default;

CollisionShapeHandle CollisionShapeCache::LoadBlob(std::span<const std::byte> blob,
                                                   std::span<const GameplayTagId> surfaceKinds)
{
    EnsureJoltRegistered(); // sRestoreFromBinaryState builds the shape via the Factory

    std::string buffer(reinterpret_cast<const char*>(blob.data()), blob.size());
    std::istringstream stream(buffer, std::ios::binary);
    JPH::StreamInWrapper in(stream);

    JPH::Shape::ShapeResult result = JPH::Shape::sRestoreFromBinaryState(in);
    if (result.HasError() || !result.IsValid())
        return CollisionShapeHandle{};

    const JPH::Ref<JPH::Shape>& shape = result.Get();
    if (!surfaceKinds.empty() && !NameSurfaces(*shape, surfaceKinds))
        return CollisionShapeHandle{};
    return Impl->Add(shape);
}

CollisionShapeCache::MeshBuild CollisionShapeCache::BuildMesh(std::span<const Vec3d> triangles)
{
    return BuildMesh(triangles, {});
}

CollisionShapeCache::MeshBuild CollisionShapeCache::BuildMesh(const SourcedTriangles& triangles)
{
    return BuildMesh(triangles.Corners, triangles.Sources);
}

CollisionShapeCache::MeshBuild CollisionShapeCache::BuildMesh(std::span<const Vec3d> triangles,
                                                              std::span<const TriangleSource> sources)
{
    EnsureJoltRegistered();
    MeshSurfaceTable materials;
    JPH::TriangleList soup;
    soup.reserve(triangles.size() / 3);
    for (std::size_t first = 0; first + 2 < triangles.size(); first += 3)
    {
        const auto corner = [&](std::size_t index) {
            const Vec3d& point = triangles[first + index];
            return JPH::Float3(point.X, point.Y, point.Z);
        };
        const auto index = static_cast<JPH::uint32>(first / 3);
        const JPH::uint32 material = index < sources.size() ? materials.IndexOf(sources[index].Surface) : 0;
        soup.push_back(JPH::Triangle(corner(0), corner(1), corner(2), material, index));
    }
    // Triangles clipped at run time meet only to within rounding.
    constexpr float kShareWithin = 1e-4f;
    JPH::MeshShapeSettings settings = TriangleMeshSettings(soup, kShareWithin);
    settings.mMaterials = materials.List();
    return BuiltFrom(*Impl, settings);
}

CollisionShapeCache::MeshBuild CollisionShapeCache::BuildMesh(const IndexedTriangles& triangles)
{
    EnsureJoltRegistered();
    JPH::VertexList points;
    points.reserve(triangles.Points.size());
    for (const Vec3d& point : triangles.Points)
        points.emplace_back(point.X, point.Y, point.Z);
    JPH::IndexedTriangleList faces;
    faces.reserve(triangles.Indices.size() / 3);
    for (std::size_t first = 0; first + 2 < triangles.Indices.size(); first += 3)
        faces.emplace_back(triangles.Indices[first], triangles.Indices[first + 1], triangles.Indices[first + 2], 0,
                           static_cast<JPH::uint32>(first / 3));
    JPH::MeshShapeSettings settings(std::move(points), std::move(faces)); // drops degenerate triangles
    return BuiltFrom(*Impl, settings);
}

void CollisionShapeCache::Release(CollisionShapeHandle handle)
{
    if (Impl->Resolve(handle) == nullptr)
        return;
    Impl->Shapes[handle.Value - 1] = nullptr;
    Impl->Free.push_back(handle.Value - 1);
}

bool CollisionShapeCache::Has(CollisionShapeHandle handle) const
{
    return Impl->Resolve(handle) != nullptr;
}

std::size_t CollisionShapeCache::SizeBytes(CollisionShapeHandle handle) const
{
    const JPH::ShapeRefC shape = Impl->Resolve(handle);
    if (shape == nullptr)
        return 0;
    return shape->GetStats().mSizeBytes;
}

std::size_t CollisionShapeCache::Count() const
{
    return Impl->Shapes.size() - Impl->Free.size();
}
