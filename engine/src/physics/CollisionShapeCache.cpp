#include <physics/CollisionShapeCache.h>

#include "CollisionShapeCacheImpl.h"
#include "JoltStartup.h"
#include "PhysicsWorldImpl.h"
#include "TriangleMeshShape.h"

#include <sstream>
#include <string>

#include <Jolt/Core/StreamWrapper.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>

CollisionShapeCache::CollisionShapeCache()
    : Impl(std::make_unique<CollisionShapeCacheImpl>())
{
}

CollisionShapeCache::~CollisionShapeCache() = default;
CollisionShapeCache::CollisionShapeCache(CollisionShapeCache&&) noexcept = default;
CollisionShapeCache& CollisionShapeCache::operator=(CollisionShapeCache&&) noexcept = default;

CollisionShapeHandle CollisionShapeCache::LoadBlob(std::span<const std::byte> blob)
{
    EnsureJoltRegistered(); // sRestoreFromBinaryState builds the shape via the Factory

    std::string buffer(reinterpret_cast<const char*>(blob.data()), blob.size());
    std::istringstream stream(buffer, std::ios::binary);
    JPH::StreamInWrapper in(stream);

    JPH::Shape::ShapeResult result = JPH::Shape::sRestoreFromBinaryState(in);
    if (result.HasError() || !result.IsValid())
        return CollisionShapeHandle{};

    return Impl->Add(result.Get());
}

CollisionShapeCache::MeshBuild CollisionShapeCache::BuildMesh(std::span<const Vec3d> triangles)
{
    EnsureJoltRegistered();
    JPH::TriangleList soup;
    soup.reserve(triangles.size() / 3);
    for (std::size_t first = 0; first + 2 < triangles.size(); first += 3)
    {
        const auto corner = [&](std::size_t index) {
            const Vec3d& point = triangles[first + index];
            return JPH::Float3(point.X, point.Y, point.Z);
        };
        const auto index = static_cast<JPH::uint32>(first / 3);
        soup.push_back(JPH::Triangle(corner(0), corner(1), corner(2), 0, index));
    }
    // Triangles clipped at run time meet only to within rounding.
    constexpr float kShareWithin = 1e-4f;
    JPH::MeshShapeSettings settings = TriangleMeshSettings(soup, kShareWithin);
    settings.mPerTriangleUserData = true;
    if (settings.mIndexedTriangles.empty())
        return MeshBuild{ .Status = MeshBuildStatus::NoTriangles };
    const JPH::Shape::ShapeResult result = settings.Create();
    if (result.HasError() || !result.IsValid())
        return MeshBuild{};
    return MeshBuild{ .Shape = Impl->Add(result.Get()), .Status = MeshBuildStatus::Built };
}

CollisionShapeHandle CollisionShapeCache::Join(std::span<const Part> parts)
{
    EnsureJoltRegistered();
    JPH::StaticCompoundShapeSettings joined;
    for (const Part& part : parts)
        if (const JPH::ShapeRefC shape = Impl->Resolve(part.Shape); shape != nullptr)
            joined.AddShape(ToJph(part.Position), JPH::Quat::sIdentity(), shape);
    if (joined.mSubShapes.empty())
        return CollisionShapeHandle{};
    const JPH::Shape::ShapeResult result = joined.Create();
    return result.HasError() || !result.IsValid() ? CollisionShapeHandle{} : Impl->Add(result.Get());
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
    JPH::Shape::VisitedShapes visited; // a joined shape counts its parts
    return shape->GetStatsRecursive(visited).mSizeBytes;
}

std::size_t CollisionShapeCache::Count() const
{
    return Impl->Shapes.size() - Impl->Free.size();
}
