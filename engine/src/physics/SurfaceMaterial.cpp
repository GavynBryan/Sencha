#include "SurfaceMaterial.h"

#include "PhysicsWorldImpl.h"

#include <Jolt/Physics/Collision/Shape/MeshShape.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <tuple>

namespace
{
// The only material anything here gives a shape.
class SurfaceMaterial final : public JPH::PhysicsMaterial
{
public:
    SurfaceMaterial(const BodySurface& surface, bool gripsAsItsBody)
        : Surface(surface)
        , GripsAsItsBody(gripsAsItsBody)
    {
    }

    BodySurface Surface;
    bool GripsAsItsBody;
};
} // namespace

JPH::uint32 SurfaceMaterials::IndexOf(const BodySurface& surface)
{
    auto found = std::ranges::find(Surfaces, surface);
    if (found == Surfaces.end() && Surfaces.size() < kMaxSurfacesOfMesh)
        found = Surfaces.insert(found, surface);
    else if (found == Surfaces.end())
        found = std::ranges::min_element(
            Surfaces, {}, [&](const BodySurface& held) {
                return std::tuple(held.Kind != surface.Kind, std::abs(held.Friction - surface.Friction));
            });
    return static_cast<JPH::uint32>(std::distance(Surfaces.begin(), found));
}

JPH::PhysicsMaterialList SurfaceMaterials::List() const
{
    JPH::PhysicsMaterialList materials;
    for (const BodySurface& surface : Surfaces)
        materials.push_back(new SurfaceMaterial(surface, false));
    return materials;
}

bool NameSurfaces(JPH::Shape& mesh, std::span<const GameplayTagId> kinds)
{
    if (mesh.GetSubType() != JPH::EShapeSubType::Mesh || kinds.size() > kMaxSurfacesOfMesh)
        return false;
    // A full list, so no index a triangle can hold is past its end.
    std::vector<JPH::PhysicsMaterialRefC> materials(kMaxSurfacesOfMesh, new SurfaceMaterial({}, true));
    for (std::size_t i = 0; i < kinds.size(); ++i)
        materials[i] = new SurfaceMaterial({ .Kind = kinds[i] }, true);
    mesh.RestoreMaterialState(materials.data(), static_cast<JPH::uint>(materials.size()));
    return true;
}

BodySurface SurfaceOf(const JPH::PhysicsMaterial* material, const BodySurface& ofBody)
{
    if (material == nullptr || material == JPH::PhysicsMaterial::sDefault)
        return ofBody;
    const auto& own = *static_cast<const SurfaceMaterial*>(material);
    if (!own.GripsAsItsBody)
        return own.Surface;
    return { .Friction = ofBody.Friction,
             .Restitution = ofBody.Restitution,
             .Kind = own.Surface.Kind.IsValid() ? own.Surface.Kind : ofBody.Kind };
}

BodySurface SurfaceAt(const JPH::Body& body, const JPH::SubShapeID& part)
{
    return SurfaceOf(body.GetShape()->GetMaterial(part),
                     { .Friction = body.GetFriction(), .Restitution = body.GetRestitution() });
}

GameplayTagId SurfaceKindAt(const PhysicsWorldImpl& world, const JPH::Body& body, const JPH::SubShapeID& part)
{
    if (const GameplayTagId kind = SurfaceAt(body, part).Kind; kind.IsValid())
        return kind;
    const auto ofBody = world.SurfaceKinds.find(body.GetID().GetIndexAndSequenceNumber());
    return ofBody != world.SurfaceKinds.end() ? ofBody->second : GameplayTagId{};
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
