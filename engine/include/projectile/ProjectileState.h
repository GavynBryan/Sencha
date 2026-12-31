#pragma once

#include <ecs/ComponentAnnotations.h>
#include <ecs/ComponentTraits.h>
#include <ecs/EntityId.h>
#include <math/Vec.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>

class World;

// The rays a spreading projectile's front is swept along, the middle one its path.
inline constexpr std::uint32_t kProjectileFrontRays = 31;
inline constexpr std::uint32_t kWholeProjectileFront = (1u << kProjectileFrontRays) - 1;
inline constexpr std::uint32_t kMiddleOfProjectileFront = 1u << (kProjectileFrontRays / 2);

// Entities one projectile may strike in its life, directly or by splash.
inline constexpr std::size_t kProjectileMaxHits = 16;

//=============================================================================
// ProjectileFlight
//
// What every machine knows about a launched projectile: who launched it, and
// the authority ticks it began and ended on. Replicated, through a codec for the
// instigator's identity; the pose travels as the entity's LocalTransform, as any
// mirrored entity's does.
//
// The two ticks are what let a machine that is drawing the world in the past
// draw a projectile only for the stretch of that past it existed in: not at its
// muzzle before it was launched, and not at the wall after it struck.
//
// A save of a kept projectile holds its instigator and never a tick: a loaded
// projectile's launch tick is the tick it is loaded on.
//=============================================================================
struct SENCHA_COMPONENT("sencha.projectile_flight")
       SENCHA_SCHEMA("ProjectileFlight")
       SENCHA_SCENE_CHUNK("PFLT")
       SENCHA_SAVED
ProjectileFlight
{
    SENCHA_FIELD("instigator") SENCHA_RUNTIME
    EntityId Instigator{};
    // Authority ticks. LaunchTick is the tick of the first step it flew; EndTick
    // is zero while it flies.
    std::uint64_t LaunchTick = 0;
    std::uint64_t EndTick = 0;
    // This machine's own: whether its meshes are drawn now. Not on the wire.
    bool Shown = true;
};

static_assert(std::is_trivially_copyable_v<ProjectileFlight>,
              "ProjectileFlight must be trivially copyable to live in ECS chunks");

//=============================================================================
// ProjectileMotion
//
// The authority's working state for a projectile still in flight, removed when
// it ends. Never replicated: no other machine moves it or decides what it meets.
// A save of a kept projectile holds all of it but its definition, which a load
// resolves again from the prefab.
//=============================================================================
struct SENCHA_COMPONENT("sencha.projectile_motion")
       SENCHA_SCHEMA("ProjectileMotion")
       SENCHA_SCENE_CHUNK("PMOT")
       SENCHA_SAVED
ProjectileMotion
{
    SENCHA_FIELD("velocity") SENCHA_RUNTIME
    Vec3d Velocity = Vec3d::Zero();
    // Seconds of flight left.
    SENCHA_FIELD("remaining") SENCHA_RUNTIME
    float Remaining = 0.0f;
    // What the launcher measured: scales the scaled effect, and the splash.
    SENCHA_FIELD("magnitude") SENCHA_RUNTIME
    float Magnitude = 0.0f;
    SENCHA_FIELD("splash_scale") SENCHA_RUNTIME
    float SplashScale = 1.0f;
    // Index into the World's ProjectileDefinitions.
    std::uint32_t Definition = 0;
    // Everything struck so far, each at most once.
    SENCHA_FIELD("hits") SENCHA_RUNTIME
    std::array<EntityId, kProjectileMaxHits> Hits{};
    SENCHA_FIELD("hit_count") SENCHA_RUNTIME
    std::uint8_t HitCount = 0;
    // Metres a front has spread since its launch or the last opening it went through.
    SENCHA_FIELD("spread") SENCHA_RUNTIME SENCHA_OPTIONAL
    float Spread = 0.0f;
    // A bit for each ray of a front nothing has stopped.
    SENCHA_FIELD("open_rays") SENCHA_RUNTIME SENCHA_OPTIONAL
    std::uint32_t OpenRays = kWholeProjectileFront;
};

static_assert(std::is_trivially_copyable_v<ProjectileMotion>,
              "ProjectileMotion must be trivially copyable to live in ECS chunks");

[[nodiscard]] inline std::span<const EntityId> StruckBy(const ProjectileMotion& motion)
{
    return { motion.Hits.data(), motion.HitCount };
}

[[nodiscard]] inline bool HasStruck(const ProjectileMotion& motion, EntityId entity)
{
    return std::ranges::find(StruckBy(motion), entity) != StruckBy(motion).end();
}

inline constexpr std::size_t kProjectileDefaultCapacity = 256;

// How many projectiles are in flight in a World, kept by ProjectileMotion's own
// lifetime so a zone that unloads with projectiles in it gives their places back,
// and how many may be (projectile.capacity): one limit, read alike by a launch
// and by whatever admits one ahead of it.
struct ProjectileCount
{
    std::size_t InFlight = 0;
    std::size_t Capacity = kProjectileDefaultCapacity;
};

#if !defined(SENCHA_CODEGEN)
template <>
struct ComponentTraits<ProjectileMotion>
{
    static void OnAdd(ProjectileMotion&, World& world, EntityId);
    static void OnRemove(const ProjectileMotion&, World& world, EntityId);
};
#endif

#if !defined(SENCHA_CODEGEN)
#  include <projectile/ProjectileState.sencha.h>
#  include <projectile/ProjectileFlightWire.h>
#endif
