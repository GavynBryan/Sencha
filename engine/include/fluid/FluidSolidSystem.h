#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <authored/VerbInvocation.h>
#include <core/assets/AssetId.h>
#include <core/assets/AssetRef.h>
#include <ecs/CachedQuery.h>
#include <ecs/EntityId.h>
#include <ecs/StoragePartitionId.h>
#include <math/Vec.h>
#include <net/NetSpawnPrefab.h>
#include <physics/components/FluidSolid.h>
#include <physics/components/FluidSolidTile.h>
#include <world/transform/TransformComponents.h>

#include <cstdint>
#include <optional>
#include <vector>

class AssetSystem;
class LoggingProvider;
class PhysicsWorld;
class World;
struct FixedLogicContext;

// Turns parts of a fluid's surface solid and lets them turn back, on the simulation authority. What is solid
// is held in tiles, each a spawn of the prefab that was asked for. docs/physics/fluid-volumes.md, "Solid patches".
class FluidSolidSystem
{
public:
    // Metres; a verb may ask for no more at once.
    static constexpr float kMostRadius = 8.0f;

    struct Services
    {
        const PhysicsWorld* Physics = nullptr;
        INetPrefabSpawner* Prefabs = nullptr;
        // Finds a prefab named by path. Without it only ids resolve.
        const AssetSystem* Assets = nullptr;
        LoggingProvider* Logging = nullptr;
    };

    FluidSolidSystem(World& world, const Services& services);

    void FixedLogic(FixedLogicContext& ctx);

    SENCHA_VERB("fluid.solidify")
    SENCHA_LABEL("Solidify fluid")
    SENCHA_CATEGORY("Physics")
    SENCHA_DESCRIPTION("Turns the surface of a fluid solid around a point, as a prefab describes. What is solid "
                       "already starts its time again, and what somebody is in stays fluid.")
    SENCHA_PHRASE("Turn the fluid within {radius} of {point} into {solid}")
    VerbAdmission Solidify(SENCHA_ARG("solid") SENCHA_LABEL("Solid") SENCHA_ASSET(Scene)
                               SENCHA_DESCRIPTION("The prefab: a scene whose root carries Fluid Solid and a Collider.")
                                   const AssetRef& solid,
                           SENCHA_ARG("point") SENCHA_LABEL("Point")
                               SENCHA_DESCRIPTION("Within half a metre of the surface.") Vec3d point,
                           SENCHA_ARG("radius") SENCHA_LABEL("Radius") SENCHA_DESCRIPTION("In metres, up to 8.")
                               SENCHA_MIN(0) float radius);

    [[nodiscard]] const World& AuthoredWorld() const { return *Entities; }

private:
    struct Stamp;
    class SurfaceCells;
    struct CornerValue
    {
        Vec2i Corner; // counted from the world's origin
        std::uint8_t Value = 0;
    };
    struct TileRecord
    {
        EntityId Tile;
        AssetId Prefab;
        Vec2i Place; // counted in tiles from the world's origin
        float Level = 0.0f;
    };

    enum class HeldBy : std::uint8_t
    {
        SamePrefab,
        AnotherPrefab
    };

    void Shrink(const FixedLogicContext& ctx);
    void FindTiles();
    struct SolidPrefab
    {
        AssetId Prefab;
        FluidSolid Solid;
    };

    // The prefab a reference names, if it can be spawned now and has what a solid needs.
    [[nodiscard]] std::optional<SolidPrefab> ReadyPrefab(const AssetRef& solid) const;
    [[nodiscard]] std::optional<Stamp> StampOf(const SolidPrefab& prefab, const Vec3d& point, float radius) const;
    // The highest value tiles of the stamp's prefab, or of any other, hold at a corner.
    [[nodiscard]] std::uint8_t ValueAt(const Stamp& stamp, Vec2i corner, HeldBy holder) const;
    // The corners the stamp would raise, by the tiles alone.
    [[nodiscard]] std::vector<CornerValue> RaisedCorners(const Stamp& stamp) const;
    // Of those, the ones on the fluid's surface that nobody is in, the solid ones first.
    [[nodiscard]] std::vector<CornerValue> CornersOf(const Stamp& stamp) const;
    void Write(const Stamp& stamp, const CornerValue& corner);
    [[nodiscard]] EntityId TileAt(const Stamp& stamp, Vec2i place) const;
    EntityId Spawn(const Stamp& stamp, Vec2i place);

    World* Entities;
    Services Host;
    CachedQuery<Query<Read<FluidSolidTile>, Read<LocalTransform>, Read<NetSpawnPrefab>>> Tiles;
    CachedQuery<Query<Read<FluidSolid>, With<FluidSolidTile>>> Shrinking;
    std::vector<TileRecord> Found; // scratch
};

#if !defined(SENCHA_CODEGEN)
#  include <fluid/FluidSolidSystem.sencha.h>
#endif
