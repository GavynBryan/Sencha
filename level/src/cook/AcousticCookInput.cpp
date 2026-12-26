#include "AcousticCookInput.h"

#include "document/EditorDocument.h"

#include <math/geometry/3d/ApertureFrame.h>
#include <physics/CollisionShape.h>
#include <physics/components/Collider.h>
#include <spatial/acoustic/SoundBlocker.h>
#include <world/registry/Registry.h>
#include <world/transform/DerivedTransform.h>

#include <algorithm>
#include <array>
#include <iterator>
#include <tuple>
#include <utility>

namespace
{
// Metres of air kept over a zone's highest solid, for open ground.
constexpr float kAirOverSolids = 8.0f;

std::array<float, 9> CoordinatesOf(const Triangle3d& triangle)
{
    const Vec3d& a = triangle.V0;
    const Vec3d& b = triangle.V1;
    const Vec3d& c = triangle.V2;
    return { a.X, a.Y, a.Z, b.X, b.Y, b.Z, c.X, c.Y, c.Z };
}

// A box less flat than this could shut a passage either way about, so it says nothing of which.
constexpr float kFlatBox = 0.5f;

// The rectangle through the middle of a flat box, square to its thin side.
std::optional<ApertureFrame> PartingOf(const CollisionShape& shape, const Transform3f& pose)
{
    const Vec3d& half = shape.HalfExtents;
    const int thin = half.X <= half.Y && half.X <= half.Z ? 0 : half.Y <= half.Z ? 1 : 2;
    const int up = thin == 1 ? 2 : 1;
    const int right = 3 - thin - up;
    if (shape.Type != CollisionShapeType::Box || half[thin] > std::min(half[up], half[right]) * kFlatBox)
        return std::nullopt;
    const auto axis = [&](int along)
    {
        Vec3d own = Vec3d::Zero();
        own[along] = 1.0f;
        return pose.Rotation.RotateVector(shape.Orientation.RotateVector(own));
    };
    ApertureFrame parting;
    parting.Origin = pose.Position + pose.Rotation.RotateVector(shape.Center);
    parting.Normal = axis(thin);
    parting.Up = axis(up);
    parting.Right = parting.Up.Cross(parting.Normal);
    parting.HalfExtents = Vec2d(half[right], half[up]);
    return parting;
}

std::array<float, 11> NumbersOf(const ApertureFrame& parting)
{
    const auto [origin, normal, up, half] = std::tie(parting.Origin, parting.Normal, parting.Up, parting.HalfExtents);
    return { origin.X, origin.Y, origin.Z, normal.X, normal.Y, normal.Z, up.X, up.Y, up.Z, half.X, half.Y };
}
} // namespace

std::vector<ApertureFrame> CollectPartings(const EditorDocument& document)
{
    std::vector<ApertureFrame> partings;
    const World& world = document.GetRegistry().Components;
    if (!world.IsRegistered<SoundBlocker>() || !world.IsRegistered<Collider>())
        return partings;
    world.ForEachComponent<SoundBlocker>([&](EntityId entity, const SoundBlocker&) {
        const Collider* collider = world.TryGet<Collider>(entity);
        if (collider == nullptr)
            return;
        const Transform3f pose = ComposeWorldTransform(world, entity);
        if (const std::optional<ApertureFrame> parting = PartingOf(ScaledCollisionShape(collider->Shape, pose.Scale), pose))
            partings.push_back(*parting);
    });
    return partings;
}

std::optional<AcousticCookInput> CollectAcousticCookInput(StaticCollisionGeometry solid,
                                                          std::span<const ProbeHaloZone> neighbours,
                                                          std::span<const ApertureFrame> partings)
{
    if (solid.Indices.empty())
        return std::nullopt;
    AcousticCookInput input{
        .Solid = std::move(solid), .Params = {}, .Zone = {}, .NeighbourSolids = {}, .Partings = {}
    };
    input.Zone = input.Solid.Bounds;
    input.Zone.Max.Y += kAirOverSolids;
    for (const ProbeHaloZone& neighbour : neighbours)
        std::ranges::copy_if(neighbour.Solids, std::back_inserter(input.NeighbourSolids),
                             [&](const Triangle3d& triangle) { return BoundsOf(triangle).Intersects(input.Zone); });
    std::ranges::sort(input.NeighbourSolids, {}, CoordinatesOf);
    const auto addPartings = [&](std::span<const ApertureFrame> of) {
        std::ranges::copy_if(of, std::back_inserter(input.Partings),
                             [&](const ApertureFrame& parting) { return ApertureBounds(parting).Intersects(input.Zone); });
    };
    addPartings(partings);
    for (const ProbeHaloZone& neighbour : neighbours)
        addPartings(neighbour.Partings);
    std::ranges::sort(input.Partings, {}, NumbersOf);
    return input;
}

AcousticBakeResult BakeAcoustics(const AcousticCookInput& input)
{
    const StaticCollisionGeometry& solid = input.Solid;
    std::vector<Triangle3d> triangles;
    triangles.reserve(solid.Indices.size() / 3 + input.NeighbourSolids.size());
    for (std::size_t i = 0; i + 2 < solid.Indices.size(); i += 3)
        triangles.push_back({ solid.Positions[solid.Indices[i]], solid.Positions[solid.Indices[i + 1]],
                              solid.Positions[solid.Indices[i + 2]] });
    const auto own = static_cast<std::uint32_t>(triangles.size());
    triangles.insert(triangles.end(), input.NeighbourSolids.begin(), input.NeighbourSolids.end());
    TriangleBvh geometry;
    geometry.Build(std::move(triangles));
    return BakeAcousticZone({ .Geometry = geometry,
                              .OwnTriangleCount = own,
                              .Materials = solid.TriangleSurfaces,
                              .Zone = input.Zone,
                              .Partings = input.Partings },
                            input.Params);
}
