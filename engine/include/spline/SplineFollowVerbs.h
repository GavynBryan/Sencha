#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <authored/VerbInvocation.h>
#include <authored/VerbResult.h>
#include <core/metadata/EnumSchema.h>
#include <ecs/EntityId.h>
#include <spline/SplineFollower.h>

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

class World;

enum class SplineFollowRefusal : std::uint8_t
{
    None,
    NoSpline,
    NoSuchStop,
};

template <>
struct EnumSchema<SplineFollowRefusal>
{
    static constexpr std::array Values = {
        EnumValue{ SplineFollowRefusal::None, "none" },
        EnumValue{ SplineFollowRefusal::NoSpline, "no_spline", "No spline", "It follows no spline that is here and has any length." },
        EnumValue{ SplineFollowRefusal::NoSuchStop, "no_such_stop", "No such stop", "Its spline has no stop of that name." },
    };
};

class SplineFollowOperations
{
public:
    explicit SplineFollowOperations(World& entities)
        : Entities(&entities)
    {
    }

    SENCHA_VERB("spline.go_to_stop")
    SENCHA_LABEL("Go to stop")
    SENCHA_PHRASE("Send {follower} to {stop}")
    SENCHA_CATEGORY("Splines")
    SENCHA_REFUSES("no_spline,no_such_stop")
    SENCHA_DESCRIPTION("Sends a follower to one stop of its spline, past any other, and it stays there. Round a closed "
                       "spline it goes on the way it was going.")
    VerbRefusal<SplineFollowRefusal> GoToStop(
        SENCHA_TARGET("follower", SplineFollower) SENCHA_LABEL("Follower") EntityId follower,
        SENCHA_ARG("stop") SENCHA_LABEL("Stop") SENCHA_DESCRIPTION("The stop's name.") std::string_view stop);

    SENCHA_VERB("spline.start")
    SENCHA_LABEL("Start along spline")
    SENCHA_PHRASE("Start {follower}[ backwards: {backwards}]")
    SENCHA_CATEGORY("Splines")
    SENCHA_REFUSES("no_spline")
    SENCHA_DESCRIPTION("Lets a follower travel its spline, waiting at the stops that ask for it, until it is halted or "
                       "sent to a stop.")
    VerbRefusal<SplineFollowRefusal> Start(
        SENCHA_TARGET("follower", SplineFollower) SENCHA_LABEL("Follower") EntityId follower,
        SENCHA_ARG("backwards") SENCHA_LABEL("Backwards")
            SENCHA_DESCRIPTION("Towards the first point. Left out, it goes on the way it was going.")
                std::optional<bool> backwards = std::nullopt);

    SENCHA_VERB("spline.halt")
    SENCHA_LABEL("Halt on spline")
    SENCHA_PHRASE("Halt {follower}")
    SENCHA_CATEGORY("Splines")
    SENCHA_REFUSES("no_spline")
    SENCHA_DESCRIPTION("Brakes a follower where it is, and it stays there.")
    VerbRefusal<SplineFollowRefusal> Halt(
        SENCHA_TARGET("follower", SplineFollower) SENCHA_LABEL("Follower") EntityId follower);

    SENCHA_QUERY("spline.is_at_stop")
    SENCHA_LABEL("Is at stop")
    SENCHA_PHRASE("{follower} is at {stop}")
    SENCHA_CATEGORY("Splines")
    SENCHA_DESCRIPTION("Whether a follower stands at a stop of its spline. One that moves past it is not at it.")
    std::optional<bool> IsAtStop(
        SENCHA_TARGET("follower", SplineFollower) SENCHA_LABEL("Follower") EntityId follower,
        SENCHA_ARG("stop") SENCHA_LABEL("Stop") SENCHA_DESCRIPTION("The stop's name.") std::string_view stop) const;

    SENCHA_QUERY("spline.distance")
    SENCHA_LABEL("Distance along spline")
    SENCHA_PHRASE("{follower}'s distance along its spline")
    SENCHA_CATEGORY("Splines")
    SENCHA_DESCRIPTION("Metres from the spline's first point, along it and before any scale of the spline's entity.")
    std::optional<double> Distance(
        SENCHA_TARGET("follower", SplineFollower) SENCHA_LABEL("Follower") EntityId follower) const;

    [[nodiscard]] const World& AuthoredWorld() const { return *Entities; }

private:
    // Null where it is on no spline it can travel.
    [[nodiscard]] const SplineFollower* Travelling(EntityId follower) const;

    World* Entities;
};

#if !defined(SENCHA_CODEGEN)
#  include <spline/SplineFollowVerbs.sencha.h>
#endif
