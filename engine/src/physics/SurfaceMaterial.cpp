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
    SurfaceMaterial(const BodySurface& surface, bool kindOnly)
        : Surface(surface)
        , KindOnly(kindOnly)
    {
    }

    BodySurface Surface;
    bool KindOnly; // its friction and restitution are its body's
};
} // namespace

JPH::uint32 MeshSurfaceTable::IndexOf(const BodySurface& surface)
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

JPH::PhysicsMaterialList MeshSurfaceTable::List() const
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
    BodySurface surface = own.KindOnly ? ofBody : own.Surface;
    surface.Kind = own.Surface.Kind.IsValid() ? own.Surface.Kind : ofBody.Kind;
    return surface;
}

BodySurface SurfaceAt(const JPH::Body& body, const JPH::SubShapeID& part)
{
    return SurfaceOf(body.GetShape()->GetMaterial(part),
                     { .Friction = body.GetFriction(), .Restitution = body.GetRestitution() });
}

BodySurface SurfaceAt(const PhysicsWorldImpl& world, const JPH::Body& body, const JPH::SubShapeID& part)
{
    const PhysicsBodyId real = world.Images.RealBody(FromJph(body.GetID()));
    BodySurface surface = SurfaceAt(*BodyOf(world, real), part);
    if (surface.Kind.IsValid())
        return surface;
    if (const auto ofBody = world.SurfaceKinds.find(real.Value);
        ofBody != world.SurfaceKinds.end())
        surface.Kind = ofBody->second;
    return surface;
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
