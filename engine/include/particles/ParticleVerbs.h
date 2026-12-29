#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <authored/VerbInvocation.h>
#include <ecs/EntityId.h>
#include <ecs/LeaseOwner.h>
#include <math/Vec.h>
#include <particles/ParticleAnchorPolicy.h>
#include <particles/ParticleEffect.h>

#include <cstdint>
#include <optional>
#include <string_view>

class ParticleRuntime;
struct ParticleSpawnRequest;
class VerbDispatcher;
class World;

// The particle operations' provider. Cosmetic: they only queue requests for the
// World's ParticleRuntime, which a machine that presents nothing lacks.
class ParticleOperations
{
public:
    ParticleOperations(World& world, const VerbDispatcher& verbs)
        : Entities(&world)
        , Verbs(&verbs)
    {
    }

    SENCHA_VERB("vfx.emit")
    SENCHA_LABEL("Emit particles")
    SENCHA_PHRASE("Emit {effect} at {point}")
    SENCHA_CATEGORY("Particles")
    SENCHA_DESCRIPTION("Plays a particle effect once, where it is told; it ends by itself, so an endless effect is refused.")
    SENCHA_COSMETIC
    VerbAdmission Emit(const VerbInvocation& invocation,
                       SENCHA_ARG("effect") SENCHA_LABEL("Effect") SENCHA_DESCRIPTION("What it spawns.")
                           SENCHA_DATA_ASSET(kParticleEffectType) AuthoredDataRef effect,
                       SENCHA_ARG("point") SENCHA_LABEL("Point") SENCHA_DESCRIPTION("Where, in world space.")
                           Vec3d point,
                       SENCHA_ARG("normal") SENCHA_LABEL("Normal")
                           SENCHA_DESCRIPTION("Which way a cone faces; the up of whatever emits it when unset or zero.")
                               SENCHA_WIDGET("direction") std::optional<Vec3d> normal = std::nullopt,
                       SENCHA_ARG("seed") SENCHA_LABEL("Seed")
                           SENCHA_DESCRIPTION("Picks the particles: the same seed spawns the same ones, 0 new ones each time.")
                               std::int64_t seed = 0,
                       SENCHA_ARG("scale") SENCHA_LABEL("Scale")
                           SENCHA_DESCRIPTION("How large it plays, of what the effect authors: its sizes, speeds and spread.")
                               SENCHA_RANGE(0.01, 1) float scale = 1.0f,
                       SENCHA_ARG("color") SENCHA_LABEL("Color")
                           SENCHA_DESCRIPTION("Multiplies the effect's own colours, linear red, green and blue; as authored when unset.")
                               SENCHA_WIDGET("color") SENCHA_RANGE(0, 1) std::optional<Vec3d> color = std::nullopt);

    SENCHA_VERB("vfx.emit_on")
    SENCHA_LABEL("Emit particles on")
    SENCHA_PHRASE("Emit {effect} on {target}[ at its {socket}]")
    SENCHA_CATEGORY("Particles")
    SENCHA_DESCRIPTION("Plays a particle effect once on the target, following it or one of its sockets until the effect "
                       "ends by itself; an endless effect is refused.")
    SENCHA_COSMETIC
    VerbAdmission EmitOn(
        const VerbInvocation& invocation,
        SENCHA_ARG("effect") SENCHA_LABEL("Effect") SENCHA_DESCRIPTION("What it plays.")
            SENCHA_DATA_ASSET(kParticleEffectType) AuthoredDataRef effect,
        SENCHA_TARGET("target") SENCHA_LABEL("Target") SENCHA_DESCRIPTION("The entity it follows.") EntityId target,
        SENCHA_ARG("socket") SENCHA_LABEL("Socket")
            SENCHA_DESCRIPTION("The rig socket it follows; the target's origin when absent or empty.")
                std::optional<std::string_view> socket = std::nullopt,
        SENCHA_ARG("position") SENCHA_LABEL("Offset") SENCHA_DESCRIPTION("Metres from the socket, in its space.")
            std::optional<Vec3d> position = std::nullopt,
        SENCHA_ARG("rotation") SENCHA_LABEL("Turn")
            SENCHA_DESCRIPTION("Pitch, yaw and roll from the socket, in degrees; a cone faces the turned up axis.")
                std::optional<Vec3d> rotation = std::nullopt,
        SENCHA_ARG("without_socket") SENCHA_LABEL("Without the socket")
            SENCHA_DESCRIPTION("Metres from the target's origin to play at while it has no such socket; left out, it "
                               "is refused, or hidden, there.")
                std::optional<Vec3d> withoutSocket = std::nullopt,
        SENCHA_ARG("space") SENCHA_LABEL("Simulation space")
            SENCHA_DESCRIPTION("World leaves particles behind as the target moves; local keeps them with it, and is refused for an effect that collides.")
                ParticleSimulationSpace space = ParticleSimulationSpace::World,
        SENCHA_ARG("seed") SENCHA_LABEL("Seed")
            SENCHA_DESCRIPTION("Picks the particles: the same seed spawns the same ones, 0 new ones each time.")
                std::int64_t seed = 0,
        SENCHA_ARG("scale") SENCHA_LABEL("Scale")
            SENCHA_DESCRIPTION("How large it plays, of what the effect authors: its sizes, speeds and spread.")
                SENCHA_RANGE(0.01, 1) float scale = 1.0f,
        SENCHA_ARG("color") SENCHA_LABEL("Color")
            SENCHA_DESCRIPTION("Multiplies the effect's own colours, linear red, green and blue; as authored when unset.")
                SENCHA_WIDGET("color") SENCHA_RANGE(0, 1) std::optional<Vec3d> color = std::nullopt);

    SENCHA_LEASE("vfx.attach")
    SENCHA_LABEL("Attach particles")
    SENCHA_PHRASE("Keep {effect} on {target}[ at its {socket}]")
    SENCHA_CATEGORY("Particles")
    SENCHA_DESCRIPTION("Plays a particle effect on the target, following it or one of its sockets, while held.")
    SENCHA_COSMETIC
    VerbAdmission Attach(
        const VerbInvocation& invocation,
        SENCHA_ARG("effect") SENCHA_LABEL("Effect") SENCHA_DESCRIPTION("What it plays.")
            SENCHA_DATA_ASSET(kParticleEffectType) AuthoredDataRef effect,
        SENCHA_TARGET("target") SENCHA_LABEL("Target") SENCHA_DESCRIPTION("The entity it follows.") EntityId target,
        SENCHA_ARG("socket") SENCHA_LABEL("Socket")
            SENCHA_DESCRIPTION("The rig socket it follows; the target's origin when absent or empty.")
                std::optional<std::string_view> socket = std::nullopt,
        SENCHA_ARG("position") SENCHA_LABEL("Offset") SENCHA_DESCRIPTION("Metres from the socket, in its space.")
            std::optional<Vec3d> position = std::nullopt,
        SENCHA_ARG("rotation") SENCHA_LABEL("Turn")
            SENCHA_DESCRIPTION("Pitch, yaw and roll from the socket, in degrees; a cone faces the turned up axis.")
                std::optional<Vec3d> rotation = std::nullopt,
        SENCHA_ARG("without_socket") SENCHA_LABEL("Without the socket")
            SENCHA_DESCRIPTION("Metres from the target's origin to play at while it has no such socket; left out, it "
                               "is refused, or hidden, there.")
                std::optional<Vec3d> withoutSocket = std::nullopt,
        SENCHA_ARG("space") SENCHA_LABEL("Simulation space")
            SENCHA_DESCRIPTION("World leaves particles behind as the target moves; local keeps them with it, and is refused for an effect that collides.")
                ParticleSimulationSpace space = ParticleSimulationSpace::World,
        SENCHA_ARG("on_release") SENCHA_LABEL("On release")
            SENCHA_DESCRIPTION("How it ends when let go.")
                ParticleEndPolicy onRelease = ParticleEndPolicy::Expire,
        SENCHA_ARG("on_target_lost") SENCHA_LABEL("On target destroyed")
            SENCHA_DESCRIPTION("How it ends when the target is destroyed.")
                ParticleEndPolicy onTargetLost = ParticleEndPolicy::Expire,
        SENCHA_ARG("seed") SENCHA_LABEL("Seed")
            SENCHA_DESCRIPTION("Picks the particles: the same seed spawns the same ones, 0 new ones each time.")
                std::int64_t seed = 0,
        SENCHA_ARG("color") SENCHA_LABEL("Color")
            SENCHA_DESCRIPTION("Multiplies the effect's own colours, linear red, green and blue; as authored when unset.")
                SENCHA_WIDGET("color") SENCHA_RANGE(0, 1) std::optional<Vec3d> color = std::nullopt);
    SENCHA_LEASE_RELEASE("vfx.attach")
    VerbAdmission EndAttach(const VerbInvocation& invocation);

    [[nodiscard]] const World& AuthoredWorld() const { return *Entities; }

private:
    VerbAdmission Hold(ParticleRuntime& runtime, AuthoredDataRef effect, ParticleSpawnRequest request);
    // Refuses what `request` could not play or follow; Accepted when it can. Fills in its effect.
    VerbAdmission Followable(AuthoredDataRef effect, ParticleSpawnRequest& request, const ParticleEffect*& played) const;

    World* Entities;
    const VerbDispatcher* Verbs;
};

#if !defined(SENCHA_CODEGEN)
#  include <particles/ParticleVerbs.sencha.h>
#endif
