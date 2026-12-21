#include "SurfaceMaterial.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace
{
// The most a mesh's triangles can name.
constexpr std::size_t kMaxSurfaces = 32;

// The only material anything here gives a shape.
class SurfaceMaterial final : public JPH::PhysicsMaterial
{
public:
    explicit SurfaceMaterial(const BodySurface& surface)
        : Surface(surface)
    {
    }

    BodySurface Surface;
};
} // namespace

JPH::uint32 SurfaceMaterials::IndexOf(const BodySurface& surface)
{
    auto found = std::ranges::find(Surfaces, surface);
    if (found == Surfaces.end() && Surfaces.size() < kMaxSurfaces)
        found = Surfaces.insert(found, surface);
    else if (found == Surfaces.end())
        found = std::ranges::min_element(
            Surfaces, {}, [&](const BodySurface& held) { return std::abs(held.Friction - surface.Friction); });
    return static_cast<JPH::uint32>(std::distance(Surfaces.begin(), found));
}

JPH::PhysicsMaterialList SurfaceMaterials::List() const
{
    JPH::PhysicsMaterialList materials;
    for (const BodySurface& surface : Surfaces)
        materials.push_back(new SurfaceMaterial(surface));
    return materials;
}

BodySurface SurfaceAt(const JPH::Body& body, const JPH::SubShapeID& part)
{
    const JPH::PhysicsMaterial* material = body.GetShape()->GetMaterial(part);
    if (material == nullptr || material == JPH::PhysicsMaterial::sDefault)
        return { body.GetFriction(), body.GetRestitution() };
    return static_cast<const SurfaceMaterial*>(material)->Surface;
}

void CombineBySurface(JPH::PhysicsSystem& system)
{
    system.SetCombineFriction([](const JPH::Body& body1, const JPH::SubShapeID& part1, const JPH::Body& body2,
                                 const JPH::SubShapeID& part2) {
        return std::sqrt(SurfaceAt(body1, part1).Friction * SurfaceAt(body2, part2).Friction);
    });
    system.SetCombineRestitution([](const JPH::Body& body1, const JPH::SubShapeID& part1, const JPH::Body& body2,
                                    const JPH::SubShapeID& part2) {
        return std::max(SurfaceAt(body1, part1).Restitution, SurfaceAt(body2, part2).Restitution);
    });
}
