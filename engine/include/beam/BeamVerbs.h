#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <authored/VerbInvocation.h>
#include <core/assets/AssetRef.h>
#include <core/metadata/EnumSchema.h>
#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <particles/ParticleEffect.h>

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

class FixedSimulationLoop;
class VerbDispatcher;
class World;
struct BeamSpec;
struct EffectTiming;

// Where a held beam ends.
enum class BeamEndFollows : std::uint8_t
{
    Point,
    Target,
    Aim,
};

template <>
struct EnumSchema<BeamEndFollows>
{
    static constexpr std::array Values = {
        EnumValue{ BeamEndFollows::Point, "point", "Point", "A point in the world, as it is told." },
        EnumValue{ BeamEndFollows::Target, "target", "Target", "An entity, where it is drawn." },
        EnumValue{ BeamEndFollows::Aim, "aim", "Aim", "Straight along its start's aim, as far as its range." },
    };
};

// vfx.beam and vfx.beam_hold: a mesh stretched from a socket to where it is told
// it ends (docs/gameplay/beams.md). Cosmetic: only a machine that presents shows
// one. A beam never traces for itself.
class BeamOperations
{
public:
    BeamOperations(World& world, const FixedSimulationLoop& clock, const VerbDispatcher& verbs);

    SENCHA_VERB("vfx.beam")
    SENCHA_LABEL("Show beam")
    SENCHA_PHRASE("Show a beam from {from} to {point}")
    SENCHA_CATEGORY("Particles")
    SENCHA_DESCRIPTION("Shows a beam from a socket of `from` to a point, for a moment.")
    SENCHA_COSMETIC
    VerbAdmission Beam(
        const VerbInvocation& invocation,
        SENCHA_ARG("from") SENCHA_LABEL("From") SENCHA_DESCRIPTION("The entity it starts at.") EntityId from,
        SENCHA_ARG("point") SENCHA_LABEL("Point") SENCHA_DESCRIPTION("Where it ends, in world space.") Vec3d point,
        SENCHA_ARG("mesh") SENCHA_LABEL("Mesh") SENCHA_DESCRIPTION("One metre long along +Z and one across.")
            SENCHA_ASSET(StaticMesh) const AssetRef& mesh,
        SENCHA_ARG("material") SENCHA_LABEL("Material") SENCHA_ASSET(Material) const AssetRef& material,
        SENCHA_ARG("socket") SENCHA_LABEL("Socket")
            SENCHA_DESCRIPTION("The rig socket it starts at; the origin of `from` when absent or empty.")
                std::optional<std::string_view> socket = std::nullopt,
        SENCHA_ARG("offset") SENCHA_LABEL("Offset") SENCHA_DESCRIPTION("Metres from the socket, in its space.")
            std::optional<Vec3d> offset = std::nullopt,
        SENCHA_ARG("without_socket") SENCHA_LABEL("Without the socket")
            SENCHA_DESCRIPTION("Metres from the origin of `from` to start at when it has no such socket; left out, no "
                               "beam shows there.")
            std::optional<Vec3d> withoutSocket = std::nullopt,
        SENCHA_ARG("width") SENCHA_LABEL("Width") SENCHA_MIN(0.001) SENCHA_UNITS("m") float width = 0.0625f,
        SENCHA_ARG("seconds") SENCHA_LABEL("Seconds") SENCHA_DESCRIPTION("How long it shows, fading at the end.")
            SENCHA_MIN(0.001) SENCHA_UNITS("s") float seconds = 0.125f,
        SENCHA_ARG("fade") SENCHA_LABEL("Fade") SENCHA_DESCRIPTION("Seconds of its time it narrows away over.")
            SENCHA_MIN(0) SENCHA_UNITS("s") float fade = 0.0f,
        SENCHA_ARG("start_stays") SENCHA_LABEL("Start stays")
            SENCHA_DESCRIPTION("Its start stays in the world where it was fired from, and does not follow the socket.")
                bool startStays = false,
        SENCHA_ARG("draw_in") SENCHA_LABEL("Draw in")
            SENCHA_DESCRIPTION("Seconds, the last of its time, in which its start runs to its end.") SENCHA_MIN(0)
                SENCHA_UNITS("s") float drawIn = 0.0f);

    SENCHA_LEASE("vfx.beam_hold")
    SENCHA_LABEL("Hold beam")
    SENCHA_PHRASE("Hold a beam from {from}[ to {point}][ to {end_target}]")
    SENCHA_CATEGORY("Particles")
    SENCHA_DESCRIPTION("Shows a beam from a socket of `from` while held; changed arguments move it without starting it "
                       "again.")
    SENCHA_COSMETIC
    SENCHA_UPDATES
    VerbAdmission Hold(
        const VerbInvocation& invocation,
        SENCHA_TARGET("from") SENCHA_LABEL("From") SENCHA_DESCRIPTION("The entity it starts at.") EntityId from,
        SENCHA_ARG("mesh") SENCHA_LABEL("Mesh") SENCHA_DESCRIPTION("One metre long along +Z and one across.")
            SENCHA_ASSET(StaticMesh) const AssetRef& mesh,
        SENCHA_ARG("material") SENCHA_LABEL("Material") SENCHA_ASSET(Material) const AssetRef& material,
        SENCHA_ARG("end_follows") SENCHA_LABEL("End follows") SENCHA_DESCRIPTION("What its end is fixed to.")
            BeamEndFollows endFollows = BeamEndFollows::Point,
        SENCHA_ARG("point") SENCHA_LABEL("Point") SENCHA_DESCRIPTION("Where it ends when it follows a point.")
            std::optional<Vec3d> point = std::nullopt,
        SENCHA_ARG("end_target") SENCHA_LABEL("End target")
            SENCHA_DESCRIPTION("What it ends at when it follows a target.")
            std::optional<EntityId> endTarget = std::nullopt,
        SENCHA_ARG("range") SENCHA_LABEL("Range")
            SENCHA_DESCRIPTION("How far along the aim it reaches when it follows aim.")
            SENCHA_MIN(0.001) SENCHA_UNITS("m") float range = 30.0f,
        SENCHA_ARG("socket") SENCHA_LABEL("Socket")
            SENCHA_DESCRIPTION("The rig socket it starts at; the origin of `from` when absent or empty.")
                std::optional<std::string_view> socket = std::nullopt,
        SENCHA_ARG("offset") SENCHA_LABEL("Offset") SENCHA_DESCRIPTION("Metres from the socket, in its space.")
            std::optional<Vec3d> offset = std::nullopt,
        SENCHA_ARG("without_socket") SENCHA_LABEL("Without the socket")
            SENCHA_DESCRIPTION("Metres from the origin of `from` to start at when it has no such socket; left out, no "
                               "beam shows there.")
            std::optional<Vec3d> withoutSocket = std::nullopt,
        SENCHA_ARG("width") SENCHA_LABEL("Width") SENCHA_MIN(0.001) SENCHA_UNITS("m") float width = 0.0625f,
        SENCHA_ARG("end_effect") SENCHA_LABEL("End effect")
            SENCHA_DESCRIPTION("A particle effect held where it ends, following the end.")
                SENCHA_DATA_ASSET(kParticleEffectType) std::optional<AuthoredDataRef> endEffect = std::nullopt,
        SENCHA_ARG("attack") SENCHA_LABEL("Attack") SENCHA_DESCRIPTION("Widening from nothing.") SENCHA_MIN(0)
            SENCHA_UNITS("s") float attack = 0.0f,
        SENCHA_ARG("release") SENCHA_LABEL("Release") SENCHA_DESCRIPTION("Narrowing away once let go.") SENCHA_MIN(0)
            SENCHA_UNITS("s") float release = 0.0f,
        SENCHA_ARG("bend") SENCHA_LABEL("Bend")
            SENCHA_DESCRIPTION("How far along the aim of `from` it goes before it turns to where it ends, from 0 to 1. It "
                               "is straight at 0, and whenever the aim is on its end.")
            SENCHA_RANGE(0, 1) float bend = 0.0f);
    SENCHA_LEASE_RELEASE("vfx.beam_hold")
    VerbAdmission EndHold(const VerbInvocation& invocation);

    [[nodiscard]] const World& AuthoredWorld() const { return *Entities; }

private:
    VerbAdmission Show(const BeamSpec& spec, const EffectTiming& timing);

    World* Entities;
    const FixedSimulationLoop* Clock;
    const VerbDispatcher* Verbs;
};

#if !defined(SENCHA_CODEGEN)
#  include <beam/BeamVerbs.sencha.h>
#endif
