#include <assets/cook/CollisionShapeCook.h>

#include "../../physics/JoltStartup.h"
#include "../../physics/TriangleMeshShape.h"

#include <cstring>
#include <sstream>

#include <Jolt/Jolt.h>

#include <Jolt/Core/StreamWrapper.h>
#include <Jolt/Math/Float3.h>

std::vector<std::byte> BakeCollisionBlob(
    std::span<const Vec3d> positions,
    std::span<const uint32_t> indices,
    std::string* error)
{
    EnsureJoltRegistered(); // Jolt allocation needs its allocator installed

    if (indices.size() < 3)
    {
        if (error != nullptr)
            *error = "collision cook: fewer than one triangle";
        return {};
    }

    const auto corner = [&](std::size_t i) {
        const Vec3d& p = positions[indices[i]];
        return JPH::Float3(p.X, p.Y, p.Z);
    };
    JPH::TriangleList triangles;
    triangles.reserve(indices.size() / 3);
    for (std::size_t i = 0; i + 2 < indices.size(); i += 3)
        triangles.push_back(JPH::Triangle(corner(i), corner(i + 1), corner(i + 2)));

    // Only corners the cook gave one position: a wider share would move the
    // level's geometry and hide a seam the cook left open.
    const JPH::Shape::ShapeResult result = TriangleMeshSettings(triangles, 0.0f).Create();
    if (result.HasError())
    {
        if (error != nullptr)
            *error = std::string("collision cook: ") + result.GetError().c_str();
        return {};
    }

    std::ostringstream stream(std::ios::binary);
    JPH::StreamOutWrapper out(stream);
    result.Get()->SaveBinaryState(out);

    const std::string serialized = stream.str();
    std::vector<std::byte> blob(serialized.size());
    std::memcpy(blob.data(), serialized.data(), serialized.size());
    return blob;
}
