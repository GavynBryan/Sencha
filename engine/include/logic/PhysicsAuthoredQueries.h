#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <core/metadata/EnumSchema.h>
#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <physics/CollisionProfiles.h>
#include <physics/PhysicsQueries.h>

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

class LocalCollisionSets;
class PhysicsWorld;
class World;

// Which triggers end a trace.
enum class TraceTriggers : std::uint8_t
{
    All,
    Fluids,
    None,
};

template <>
struct EnumSchema<TraceTriggers>
{
    static constexpr std::array Values = {
        EnumValue{ TraceTriggers::All, "all", "All", "Any trigger, where the ray enters it." },
        EnumValue{ TraceTriggers::Fluids, "fluids", "Fluids", "A fluid volume, where the ray goes through its surface." },
        EnumValue{ TraceTriggers::None, "none", "None", "No trigger: solid things alone." },
    };
};

// What physics.trace answers. `Entity` may be invalid on a hit, for a body no entity owns.
// `Point` on a miss is where the ray ended.
// `Link` is the last world link between the ignored entity and a hit, point and normal past it. None on a miss.
struct SENCHA_RECORD PhysicsTraceAnswer
{
    SENCHA_FIELD("hit")
    SENCHA_LABEL("Hit")
    bool Hit = false;

    SENCHA_FIELD("entity")
    SENCHA_LABEL("Entity")
    EntityId Entity{};

    SENCHA_FIELD("point")
    SENCHA_LABEL("Point")
    Vec3d Point = Vec3d::Zero();

    SENCHA_FIELD("normal")
    SENCHA_LABEL("Normal")
    Vec3d Normal = Vec3d::Zero();

    SENCHA_FIELD("link")
    SENCHA_LABEL("Through link")
    EntityId Link{};

    SENCHA_FIELD("surface")
    SENCHA_LABEL("Surface")
    GameplayTagId SurfaceKind{};

    SENCHA_FIELD("region")
    SENCHA_LABEL("Region")
    GameplayTagId Region{};

    // Which way is up at the point for the ignored entity, struck or not. Zero where no living entity is ignored.
    SENCHA_FIELD("up")
    SENCHA_LABEL("Up")
    Vec3d Up = Vec3d::Zero();
};

// The physics queries, answered from a physics world. Triggers count for an overlap, and for a
// trace unless it says otherwise; characters and triggers do not count for a clear path.
// A trace continues through one world link `entities` resolves. A clear path does not:
// it asks whether a line reaches its end, which a line through a link never does.
class PhysicsQueryOperations
{
public:
    // With `sets`, a trace meets the local collision sets at the apertures it passes.
    PhysicsQueryOperations(const PhysicsWorld& physics, const World& entities,
                           const LocalCollisionSets* sets = nullptr)
        : Bodies(physics)
        , Physics(physics)
        , Sets(sets)
        , Entities(entities)
    {
    }

    SENCHA_QUERY("physics.trace")
    SENCHA_LABEL("Trace")
    SENCHA_PHRASE("what is struck from {origin} along {direction}")
    SENCHA_CATEGORY("Physics")
    SENCHA_DESCRIPTION("The first body a ray strikes, through a world link for one hop. The ignored entity is taken "
                       "for whoever holds the origin: within 2.5 m of it, an origin past a link's opening that it is not "
                       "through starts on the far side. Up is which way is up at the point for that entity, against the "
                       "way things it lets go of there fall. With no living ignored entity it is zero.")
    std::optional<PhysicsTraceAnswer> Trace(
        SENCHA_ARG("origin") SENCHA_LABEL("Origin") SENCHA_HELD_POINT Vec3d origin,
        SENCHA_ARG("direction") SENCHA_LABEL("Direction") Vec3d direction,
        SENCHA_ARG("range") SENCHA_LABEL("Range") SENCHA_DESCRIPTION("How far the ray reaches, in meters.") SENCHA_MIN(0)
            float range,
        SENCHA_ARG("ignore") SENCHA_LABEL("Ignore") SENCHA_DESCRIPTION("An entity whose bodies the query passes through.")
            std::optional<EntityId> ignore = std::nullopt,
        SENCHA_ARG("profile") SENCHA_LABEL("Collision profile")
            SENCHA_DESCRIPTION("What it asks as: Shot, Sight or a profile the content declares. It meets what that "
                               "meets and what meets that; left out, it meets everything.")
            std::optional<CollisionProfileId> profile = std::nullopt,
        SENCHA_ARG("triggers") SENCHA_LABEL("Triggers") SENCHA_DESCRIPTION("Which triggers end the ray.")
            TraceTriggers triggers = TraceTriggers::All) const;

    SENCHA_QUERY("physics.ray_end")
    SENCHA_LABEL("Ray end")
    SENCHA_PHRASE("where a ray from {origin} along {direction} ends")
    SENCHA_CATEGORY("Physics")
    SENCHA_DESCRIPTION("Where a ray ends: at the first thing Trace would strike, or at its full range. For what is shown "
                       "or done there whether or not anything was struck.")
    std::optional<Vec3d> RayEnd(
        SENCHA_ARG("origin") SENCHA_LABEL("Origin") SENCHA_HELD_POINT Vec3d origin,
        SENCHA_ARG("direction") SENCHA_LABEL("Direction") Vec3d direction,
        SENCHA_ARG("range") SENCHA_LABEL("Range") SENCHA_DESCRIPTION("How far the ray reaches, in meters.") SENCHA_MIN(0)
            float range,
        SENCHA_ARG("ignore") SENCHA_LABEL("Ignore") SENCHA_DESCRIPTION("An entity whose bodies the query passes through.")
            std::optional<EntityId> ignore = std::nullopt,
        SENCHA_ARG("profile") SENCHA_LABEL("Collision profile")
            SENCHA_DESCRIPTION("What it asks as: Shot, Sight or a profile the content declares. It meets what that "
                               "meets and what meets that; left out, it meets everything.")
            std::optional<CollisionProfileId> profile = std::nullopt,
        SENCHA_ARG("triggers") SENCHA_LABEL("Triggers") SENCHA_DESCRIPTION("Which triggers end the ray.")
            TraceTriggers triggers = TraceTriggers::All) const;

    SENCHA_QUERY("physics.overlap")
    SENCHA_LABEL("Overlap")
    SENCHA_PHRASE("what is within {radius} of {position}")
    SENCHA_CATEGORY("Physics")
    SENCHA_DESCRIPTION("Every entity whose body overlaps a sphere. The ignored entity is taken for whoever holds the "
                       "position: within 2.5 m of it, a position past a link's opening that it is not through is on "
                       "the far side. Leave ignore out for a point a trace struck past a link, which is there already.")
    std::vector<EntityId> Overlap(
        SENCHA_ARG("position") SENCHA_LABEL("Position") SENCHA_HELD_POINT Vec3d position,
        SENCHA_ARG("radius") SENCHA_LABEL("Radius") SENCHA_DESCRIPTION("In meters.") SENCHA_MIN(0.001) float radius,
        SENCHA_ARG("ignore") SENCHA_LABEL("Ignore") SENCHA_DESCRIPTION("An entity whose bodies the query passes through.")
            std::optional<EntityId> ignore = std::nullopt,
        SENCHA_ARG("profile") SENCHA_LABEL("Collision profile")
            SENCHA_DESCRIPTION("What it asks as: Shot, Sight or a profile the content declares. It meets what that "
                               "meets and what meets that; left out, it meets everything.")
            std::optional<CollisionProfileId> profile = std::nullopt) const;

    SENCHA_QUERY("physics.clear_path")
    SENCHA_LABEL("Clear path")
    SENCHA_PHRASE("the way from {from} to {to} is clear")
    SENCHA_CATEGORY("Physics")
    SENCHA_DESCRIPTION("Whether a line, or an upright capsule centred on it, reaches the end without meeting anything "
                       "solid. Characters and triggers do not count.")
    bool ClearPath(
        SENCHA_ARG("from") SENCHA_LABEL("From") Vec3d from,
        SENCHA_ARG("to") SENCHA_LABEL("To") Vec3d to,
        SENCHA_ARG("radius") SENCHA_LABEL("Radius") SENCHA_DESCRIPTION("The capsule's, in meters; zero tests a line.")
            SENCHA_MIN(0) float radius,
        SENCHA_ARG("height") SENCHA_LABEL("Height") SENCHA_DESCRIPTION("The capsule's whole height, in meters.")
            SENCHA_MIN(0) float height,
        SENCHA_ARG("ignore") SENCHA_LABEL("Ignore") SENCHA_DESCRIPTION("An entity whose bodies the query passes through.")
            std::optional<EntityId> ignore = std::nullopt,
        SENCHA_ARG("profile") SENCHA_LABEL("Collision profile")
            SENCHA_DESCRIPTION("What it asks as: Shot, Sight or a profile the content declares. It meets what that "
                               "meets and what meets that; left out, it meets everything.")
            std::optional<CollisionProfileId> profile = std::nullopt) const;

    SENCHA_QUERY("physics.speed")
    SENCHA_LABEL("Speed")
    SENCHA_PHRASE("how fast {target} is going")
    SENCHA_CATEGORY("Physics")
    SENCHA_DESCRIPTION("How fast a character or a physics body is going, in metres a second, whichever way. Unavailable "
                       "for anything else, and for another player's character on a client, which is not sent it.")
    SENCHA_UNITS("m/s")
    std::optional<float> Speed(SENCHA_ARG("target") SENCHA_LABEL("Target") EntityId target) const;

    [[nodiscard]] const World& AuthoredWorld() const { return Entities; }

private:
    [[nodiscard]] CollisionFilter FilterOf(const std::optional<CollisionProfileId>& profile) const;

    const PhysicsWorld& Bodies;
    PhysicsQueries Physics;
    const LocalCollisionSets* Sets = nullptr;
    const World& Entities;
};

#if !defined(SENCHA_CODEGEN)
#  include <logic/PhysicsAuthoredQueries.sencha.h>
#endif
