#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <authored/AuthoredEventDispatcher.h>
#include <authored/VerbInvocation.h>
#include <authored/VerbRegistry.h>
#include <controller/Aim.h>
#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <physics/LinkedPhysicsQueries.h>
#include <physics/PhysicsQueries.h>

#include <optional>
#include <string_view>

class LocalCollisionSets;
class PhysicsWorld;
class World;

struct SENCHA_EVENT("interact.use")
       SENCHA_EVENT_INSTIGATOR("activator")
       SENCHA_LABEL("Used")
       SENCHA_PHRASE("{source} is used[ by {activator}]")
       SENCHA_CATEGORY("Interaction")
       SENCHA_DESCRIPTION("Someone used this: it was the first thing their aim struck, within their reach.")
InteractUse
{
    SENCHA_FIELD("activator")
    SENCHA_LABEL("Activator")
    SENCHA_TOOLTIP("Who used it.")
    EntityId Activator{};
};

struct UseCandidate
{
    EntityId Target{};
    Vec3d Point = Vec3d::Zero();
    float Distance = 0.0f;
    AuthoredEventAvailability Availability{};
    // The link the aim reached it by; Point is past it.
    std::optional<LinkPassage> Through{};
};

// Read-only. `ray` is given in the space `activator` stands in, its direction a unit vector, and is cast by
// RaycastFromOwner: it reaches through one link that a traveller may enter.
[[nodiscard]] UseCandidate FindUseCandidate(AuthoredEventDispatcher& events, const World& world,
                                            const PhysicsQueries& physics, const LocalCollisionSets* sets,
                                            EntityId activator, const Aim& ray, float range);

class InteractUseOperations
{
public:
    // With `sets`, the aim meets the local collision sets at the apertures it passes.
    InteractUseOperations(const World& world, const PhysicsWorld& physics, AuthoredEventDispatcher& events,
                          const LocalCollisionSets* sets = nullptr);

    SENCHA_VERB("interact.use")
    SENCHA_LABEL("Use")
    SENCHA_PHRASE("Have {activator} use what is within {range}")
    SENCHA_CATEGORY("Interaction")
    SENCHA_DESCRIPTION("Uses the one thing the activator points at: the first body its aim strikes within range, when "
                       "that entity answers interact.use. Reaches through one world link. Trigger volumes are passed "
                       "through. Authority only.")
    VerbAdmission Use(SENCHA_TARGET("activator") SENCHA_LABEL("Activator")
                          SENCHA_DESCRIPTION("Who is using it, and whose aim is cast.") EntityId activator,
                      SENCHA_ARG("range") SENCHA_LABEL("Range") SENCHA_DESCRIPTION("How far, in metres, the ray reaches.")
                          SENCHA_MIN(0) float range,
                      SENCHA_ARG("origin") SENCHA_LABEL("Origin")
                          SENCHA_DESCRIPTION("Where the ray starts. The activator's aim when absent.") SENCHA_HELD_POINT
                              std::optional<Vec3d> origin = std::nullopt,
                      SENCHA_ARG("direction") SENCHA_LABEL("Direction")
                          SENCHA_DESCRIPTION("Which way the ray goes. The activator's aim when absent.")
                              SENCHA_WIDGET("direction") std::optional<Vec3d> direction = std::nullopt);

    [[nodiscard]] const World& AuthoredWorld() const { return *Entities; }

private:
    const World* Entities;
    PhysicsQueries Physics;
    AuthoredEventDispatcher* Events;
    const LocalCollisionSets* Sets;
};

#if !defined(SENCHA_CODEGEN)
#  include <logic/InteractUse.sencha.h>
#endif
