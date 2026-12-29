#include <fluid/FluidSolidSystem.h>

#include <app/GameContexts.h>
#include <assets/runtime/AssetSystem.h>
#include <core/hash/SplitMix64.h>
#include <ecs/World.h>
#include <math/IsFinite.h>
#include <math/Quat.h>
#include <math/geometry/3d/OrthonormalBasis.h>
#include <physics/FluidQuery.h>
#include <physics/FluidSolidShape.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsWorld.h>
#include <physics/components/CharacterController.h>
#include <physics/components/Collider.h>
#include <physics/components/RigidBody.h>
#include <runtime/spawn/PrefabRootComponent.h>
#include <world/SimulationAuthority.h>
#include <world/WorldGravity.h>
#include <world/transform/TransformHistory.h>
#include <zone/KeptWithZone.h>
#include <zone/ZoneStateMemory.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace
{
constexpr int kMostValue = 255;
// A full corner turns fluid after this many equal steps, which every tile takes on the same ticks: so the
// corners two tiles share always agree.
constexpr int kStepsToFluid = 32;
constexpr int kStepValue = (kMostValue + 1 - kFluidSolidFrom) / kStepsToFluid;
// How far from the surface a point may be, and levels may differ and be one.
constexpr float kSurfaceReach = 0.5f;
constexpr float kSameLevel = 0.01f;
// What touches the slab's faces is not in it.
constexpr float kTouching = 0.02f;

int TileOf(int corner)
{
    return static_cast<int>(std::floor(static_cast<float>(corner) / static_cast<float>(kFluidSolidCells)));
}

// Whether the tile at `place` has the corner, which the tiles beside it may have too.
bool HasCorner(Vec2i place, Vec2i corner)
{
    const Vec2i in = corner - place * kFluidSolidCells;
    return in.X >= 0 && in.X < kFluidSolidCorners && in.Y >= 0 && in.Y < kFluidSolidCorners;
}

// The steps that fall in the tick that ends at `seconds`.
int StepsIn(double seconds, double tickSeconds, float lasts)
{
    if (lasts <= 0.0f)
        return 0;
    const double perSecond = kStepsToFluid / static_cast<double>(lasts);
    const double steps = std::floor(seconds * perSecond) - std::floor((seconds - tickSeconds) * perSecond);
    return static_cast<int>(std::min(steps, static_cast<double>(kStepsToFluid)));
}

FluidSolidTile Lowered(FluidSolidTile tile, int by)
{
    for (int v = 0; v < kFluidSolidCorners; ++v)
        for (int u = 0; u < kFluidSolidCorners; ++u)
            tile.Set(u, v, static_cast<std::uint8_t>(std::max(tile.At(u, v) - by, 0)));
    return tile;
}

// Solid inside the radius, and blended so that the edge between two corners falls on it.
std::uint8_t ValueWithin(float radius, float distance)
{
    const float inside = (radius - distance) / kFluidSolidCellMetres;
    const float value = static_cast<float>(kFluidSolidFrom) * (1.0f + inside);
    return static_cast<std::uint8_t>(std::clamp(value, 0.0f, static_cast<float>(kMostValue)));
}

// Metres the edge falls short of `radius` at a corner. It is the corner's own, so solidifying again leaves the edge.
float ShortfallAt(Vec2i corner, float unevenness, float radius)
{
    std::uint64_t place = std::uint64_t{ static_cast<std::uint32_t>(corner.X) } << 32
        | static_cast<std::uint32_t>(corner.Y);
    return SplitMix64Unit(place) * std::clamp(unevenness, 0.0f, 0.5f * radius);
}

bool Moves(const World& world, EntityId entity)
{
    const RigidBody* body = world.TryGet<RigidBody>(entity);
    return world.HasComponent<CharacterController>(entity) || (body != nullptr && body->Motion != BodyMotion::Static);
}
} // namespace

// One solidify: what of, where, and the level grid it lies on.
struct FluidSolidSystem::Stamp
{
    AssetId Prefab;
    FluidSolid Solid;
    StoragePartitionId Partition;
    Vec3d Up;
    Vec3d AlongU;
    Vec3d AlongV;
    float Level = 0.0f;
    Vec3d Centre;
    float Radius = 0.0f;

    [[nodiscard]] Vec3d PointAt(float u, float v) const
    {
        return (AlongU * u + AlongV * v) * kFluidSolidCellMetres + Up * Level;
    }
    [[nodiscard]] Quatf Facing() const { return Quatf::FromBasis(AlongU, Up, AlongV); }
    // Across the slab at `at`, `half` metres each way and short of its faces.
    [[nodiscard]] std::vector<EntityId> MoversIn(const World& world, const PhysicsQueries& queries, const Vec3d& at,
                                                 float half) const
    {
        const float tall = std::max(0.5f * Solid.Thickness - kTouching, 0.5f * kTouching);
        std::vector<EntityId> found;
        queries.OverlapShape(CollisionShape::MakeBox(Vec3d(half, tall, half)),
                             at + Up * (Solid.Rise - 0.5f * Solid.Thickness), Facing(), found);
        std::erase_if(found, [&](EntityId entity) { return !Moves(world, entity); });
        return found;
    }
};

// Which cells of a stamp's grid have their middle on its surface, each asked once and only when it is needed.
class FluidSolidSystem::SurfaceCells
{
public:
    SurfaceCells(const World& world, const PhysicsQueries& queries, const Stamp& stamp)
        : Entities(world)
        , Queries(queries)
        , Of(stamp)
    {
    }

    [[nodiscard]] bool AnyRound(Vec2i corner)
    {
        return IsWet(corner) || IsWet(corner - Vec2i(1, 0)) || IsWet(corner - Vec2i(0, 1)) || IsWet(corner - Vec2i(1, 1));
    }

private:
    struct Cell
    {
        Vec2i First; // its first corner
        bool Wet = false;
    };

    bool IsWet(Vec2i first)
    {
        if (const auto known = std::ranges::find(Asked, first, &Cell::First); known != Asked.end())
            return known->Wet;
        const Vec3d middle = Of.PointAt(static_cast<float>(first.X) + 0.5f, static_cast<float>(first.Y) + 0.5f);
        const std::optional<FluidSample> fluid = QueryFluidAt(Entities, Queries, middle - Of.Up * kSameLevel);
        const bool wet = fluid && std::abs(fluid->Surface.SignedDistanceTo(middle)) <= kSameLevel;
        Asked.push_back({ .First = first, .Wet = wet });
        return wet;
    }

    const World& Entities;
    const PhysicsQueries& Queries;
    const Stamp& Of;
    std::vector<Cell> Asked;
};

FluidSolidSystem::FluidSolidSystem(World& world, const Services& services)
    : Entities(&world)
    , Host(services)
{
}

void FluidSolidSystem::FixedLogic(FixedLogicContext& ctx)
{
    if (!Entities->IsRegistered<FluidSolidTile>() || !IsSimulationAuthority(*Entities))
        return;
    Shrink(ctx);
}

void FluidSolidSystem::Shrink(const FixedLogicContext& ctx)
{
    const double seconds = static_cast<double>(ctx.Time.TickIndex) * ctx.Time.DeltaSeconds;
    std::vector<std::pair<EntityId, int>> due;
    Shrinking.In(*Entities).ForEachChunkIn(ctx.Partitions, [&](auto& view) {
        const auto solids = view.template Read<FluidSolid>();
        for (std::uint32_t row = 0; row < view.Count(); ++row)
            if (const int steps = StepsIn(seconds, ctx.Time.DeltaSeconds, solids[row].Lasts); steps > 0)
                due.emplace_back(view.Entity(row), steps);
    });
    for (const auto& [entity, steps] : due)
    {
        FluidSolidTile& tile = *Entities->TryGet<FluidSolidTile>(entity);
        tile = Lowered(tile, steps * kStepValue);
        if (!AnySolid(tile))
            Host.Prefabs->Despawn(*Entities, entity);
    }
}

VerbAdmission FluidSolidSystem::Solidify(const AssetRef& solid, Vec3d point, float radius)
{
    if (!IsSimulationAuthority(*Entities) || Host.Physics == nullptr || Host.Prefabs == nullptr
        || Host.Logging == nullptr || !IsFinite(point) || !(radius > 0.0f) || radius > kMostRadius)
        return VerbAdmission::Refused;
    const std::optional<SolidPrefab> prefab = ReadyPrefab(solid);
    if (!prefab)
        return VerbAdmission::UnresolvedReference;
    const std::optional<Stamp> stamp = StampOf(*prefab, point, radius);
    if (!stamp)
        return VerbAdmission::Refused;
    FindTiles();
    const std::vector<CornerValue> corners = CornersOf(*stamp);
    for (const CornerValue& corner : corners)
        Write(*stamp, corner);
    return corners.empty() ? VerbAdmission::Refused : VerbAdmission::Accepted;
}

std::optional<FluidSolidSystem::SolidPrefab> FluidSolidSystem::ReadyPrefab(const AssetRef& solid) const
{
    const AssetId prefab = Host.Assets != nullptr ? Host.Assets->IdOf(solid, AssetType::Scene) : solid.Id;
    if (!prefab.IsValid() || Host.Prefabs->Prepare(prefab) != NetPrefabReadiness::Ready
        || Host.Prefabs->RootComponent(prefab, ResolveComponentTypeId<Collider>()) == nullptr)
        return std::nullopt;
    const std::optional<FluidSolid> authored =
        AuthoredPrefabRoot<FluidSolid>(*Host.Prefabs, prefab, *Entities, *Host.Logging);
    return authored ? std::optional(SolidPrefab{ .Prefab = prefab, .Solid = *authored }) : std::nullopt;
}

std::optional<FluidSolidSystem::Stamp> FluidSolidSystem::StampOf(const SolidPrefab& prefab, const Vec3d& point,
                                                                 float radius) const
{
    const PhysicsQueries queries(*Host.Physics);
    const std::optional<Plane> surface = FluidSurfaceNear(*Entities, queries, point, kSurfaceReach);
    if (!(prefab.Solid.Thickness > 0.0f) || !surface)
        return std::nullopt;
    const Vec3d up = surface->Normal;
    const Vec3d centre = point - up * surface->SignedDistanceTo(point);
    const std::optional<FluidSample> fluid = QueryFluidAt(*Entities, queries, centre - up * kSameLevel);
    if (!fluid)
        return std::nullopt;
    const auto [alongU, alongV] = OrthonormalBasisOf(up);
    return Stamp{ .Prefab = prefab.Prefab,
                  .Solid = prefab.Solid,
                  .Partition = Entities->GetEntityPartition(fluid->Volume),
                  .Up = up,
                  .AlongU = alongU,
                  .AlongV = alongV,
                  .Level = up.Dot(centre),
                  .Centre = centre,
                  .Radius = radius };
}

void FluidSolidSystem::FindTiles()
{
    const Vec3d up = WorldGravityOf(*Entities).Up;
    const auto [alongU, alongV] = OrthonormalBasisOf(up);
    const auto placeAlong = [](const Vec3d& axis, const Vec3d& at) {
        return static_cast<int>(std::lround(axis.Dot(at) / kFluidSolidTileMetres));
    };
    Found.clear();
    Tiles.In(*Entities).ForEachChunk([&](auto& view) {
        const auto places = view.template Read<LocalTransform>();
        const auto prefabs = view.template Read<NetSpawnPrefab>();
        for (std::uint32_t row = 0; row < view.Count(); ++row)
        {
            const Vec3d& at = places[row].Value.Position;
            Found.push_back({ .Tile = view.Entity(row),
                              .Prefab = prefabs[row].Scene,
                              .Place = Vec2i(placeAlong(alongU, at), placeAlong(alongV, at)),
                              .Level = up.Dot(at) });
        }
    });
}

std::uint8_t FluidSolidSystem::ValueAt(const Stamp& stamp, Vec2i corner, HeldBy holder) const
{
    std::uint8_t most = 0;
    for (const TileRecord& record : Found)
    {
        const HeldBy heldBy = record.Prefab == stamp.Prefab ? HeldBy::SamePrefab : HeldBy::AnotherPrefab;
        if (heldBy != holder || std::abs(record.Level - stamp.Level) > kSameLevel
            || !HasCorner(record.Place, corner))
            continue;
        const Vec2i in = corner - record.Place * kFluidSolidCells;
        most = std::max(most, std::as_const(*Entities).TryGet<FluidSolidTile>(record.Tile)->At(in.X, in.Y));
    }
    return most;
}

std::vector<FluidSolidSystem::CornerValue> FluidSolidSystem::RaisedCorners(const Stamp& stamp) const
{
    const float reach = stamp.Radius / kFluidSolidCellMetres + 1.0f;
    const float middleU = stamp.AlongU.Dot(stamp.Centre) / kFluidSolidCellMetres;
    const float middleV = stamp.AlongV.Dot(stamp.Centre) / kFluidSolidCellMetres;
    std::vector<CornerValue> raised;
    for (int v = static_cast<int>(std::floor(middleV - reach)); static_cast<float>(v) <= middleV + reach; ++v)
        for (int u = static_cast<int>(std::floor(middleU - reach)); static_cast<float>(u) <= middleU + reach; ++u)
        {
            const Vec2i corner(u, v);
            const float radius = stamp.Radius - ShortfallAt(corner, stamp.Solid.Unevenness, stamp.Radius);
            const float distance = (stamp.PointAt(static_cast<float>(u), static_cast<float>(v)) - stamp.Centre).Magnitude();
            const std::uint8_t value = ValueWithin(radius, distance);
            if (value > 0 && value > ValueAt(stamp, corner, HeldBy::SamePrefab)
                && ValueAt(stamp, corner, HeldBy::AnotherPrefab) < kFluidSolidFrom)
                raised.push_back({ corner, value });
        }
    return raised;
}

std::vector<FluidSolidSystem::CornerValue> FluidSolidSystem::CornersOf(const Stamp& stamp) const
{
    std::vector<CornerValue> corners = RaisedCorners(stamp);
    if (corners.empty())
        return corners;
    const PhysicsQueries queries(*Host.Physics);
    SurfaceCells wet(*Entities, queries, stamp);
    const float reach = stamp.Radius + 2.0f * kFluidSolidCellMetres;
    const bool crowded = !stamp.MoversIn(*Entities, queries, stamp.Centre, reach).empty();
    const auto taken = [&](Vec2i corner) {
        const Vec3d at = stamp.PointAt(static_cast<float>(corner.X), static_cast<float>(corner.Y));
        return crowded && ValueAt(stamp, corner, HeldBy::SamePrefab) < kFluidSolidFrom
            && !stamp.MoversIn(*Entities, queries, at, kFluidSolidCellMetres).empty();
    };
    std::erase_if(corners, [&](const CornerValue& raised) { return !wet.AnyRound(raised.Corner) || taken(raised.Corner); });
    std::ranges::stable_partition(corners, [](const CornerValue& corner) { return corner.Value >= kFluidSolidFrom; });
    return corners;
}

// In every tile that has the corner. Only a solid one is worth making a tile for.
void FluidSolidSystem::Write(const Stamp& stamp, const CornerValue& corner)
{
    const Vec2i last(TileOf(corner.Corner.X), TileOf(corner.Corner.Y));
    for (const Vec2i place : { last, last - Vec2i(1, 0), last - Vec2i(0, 1), last - Vec2i(1, 1) })
    {
        if (!HasCorner(place, corner.Corner))
            continue;
        EntityId tile = TileAt(stamp, place);
        if (!tile.IsValid() && corner.Value >= kFluidSolidFrom)
            tile = Spawn(stamp, place);
        if (!tile.IsValid())
            continue;
        const Vec2i in = corner.Corner - place * kFluidSolidCells;
        Entities->TryGet<FluidSolidTile>(tile)->Set(in.X, in.Y, corner.Value);
    }
}

EntityId FluidSolidSystem::TileAt(const Stamp& stamp, Vec2i place) const
{
    const auto found = std::ranges::find_if(Found, [&](const TileRecord& record) {
        return record.Prefab == stamp.Prefab && record.Place == place
            && std::abs(record.Level - stamp.Level) <= kSameLevel;
    });
    return found != Found.end() ? found->Tile : EntityId{};
}

EntityId FluidSolidSystem::Spawn(const Stamp& stamp, Vec2i place)
{
    const EntityId tile = Host.Prefabs->Instantiate(stamp.Prefab, *Entities, stamp.Partition);
    if (!tile.IsValid())
        return tile;
    const Vec2i first = place * kFluidSolidCells;
    FluidSolidTile corners;
    for (int v = 0; v < kFluidSolidCorners; ++v)
        for (int u = 0; u < kFluidSolidCorners; ++u)
            corners.Set(u, v, ValueAt(stamp, first + Vec2i(u, v), HeldBy::SamePrefab));
    Entities->AddComponent<FluidSolidTile>(tile, corners);
    PlaceSpawnedRoot(*Entities, tile, stamp.PointAt(static_cast<float>(first.X), static_cast<float>(first.Y)),
                     stamp.Facing());
    ReplicateSpawnedPrefab(*Entities, tile, stamp.Prefab);
    if (KeepsLevelState(*Entities))
        (void)KeepWithZone(*Entities, tile);
    Found.push_back({ .Tile = tile, .Prefab = stamp.Prefab, .Place = place, .Level = stamp.Level });
    return tile;
}
