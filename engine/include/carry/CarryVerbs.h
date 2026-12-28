#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <authored/VerbResult.h>
#include <core/metadata/EnumSchema.h>
#include <ecs/EntityId.h>

#include <array>
#include <cstdint>
#include <optional>

class BodyCarrySystem;
class PhysicsWorld;
class World;

enum class CarryRefusal : std::uint8_t
{
    None,
    NotDynamic,
    IsDebris,
    OutOfReach,
    AlreadyCarried,
    AlreadyCarrying,
    InChain,
    StoodOn,
    TooHeavy,
    NotCarrying,
};

template <>
struct EnumSchema<CarryRefusal>
{
    static constexpr std::array Values = {
        EnumValue{ CarryRefusal::None, "none" },
        EnumValue{ CarryRefusal::NotDynamic, "not_dynamic", "Not dynamic", "Only a dynamic rigid body can be carried." },
        EnumValue{ CarryRefusal::IsDebris, "is_debris", "Is debris",
                   "Each machine has its own, so no player could see another carry it." },
        EnumValue{ CarryRefusal::OutOfReach, "out_of_reach", "Out of reach" },
        EnumValue{ CarryRefusal::AlreadyCarried, "already_carried", "Already carried", "Someone else has it." },
        EnumValue{ CarryRefusal::AlreadyCarrying, "already_carrying", "Already carrying", "The carrier has something." },
        EnumValue{ CarryRefusal::InChain, "in_chain", "In a chain",
                  "The carrier is carried, or the body carries something. Carries do not chain." },
        EnumValue{ CarryRefusal::StoodOn, "stood_on", "Stood on", "The carrier stands on it." },
        EnumValue{ CarryRefusal::TooHeavy, "too_heavy", "Too heavy" },
        EnumValue{ CarryRefusal::NotCarrying, "not_carrying", "Not carrying" },
    };
};

class CarryOperations
{
public:
    CarryOperations(World& entities, PhysicsWorld& physics, const BodyCarrySystem& carries)
        : Entities(&entities)
        , Physics(&physics)
        , Carries(&carries)
    {
    }

    SENCHA_VERB("carry.take")
    SENCHA_LABEL("Carry")
    SENCHA_PHRASE("Have {carrier} carry {body}")
    SENCHA_CATEGORY("Physics")
    SENCHA_REFUSES("not_dynamic,is_debris,out_of_reach,already_carried,already_carrying,in_chain,stood_on,too_heavy")
    SENCHA_DESCRIPTION("Takes up a dynamic body and carries it in front of the carrier's aim, on a spring. It still "
                       "collides with everything but the carrier.")
    VerbRefusal<CarryRefusal> Take(
        SENCHA_TARGET("carrier") SENCHA_LABEL("Carrier") EntityId carrier,
        SENCHA_ARG("body") SENCHA_LABEL("Body") SENCHA_DESCRIPTION("What is taken up.") EntityId body,
        SENCHA_ARG("distance") SENCHA_LABEL("Distance")
            SENCHA_DESCRIPTION("Metres from the carrier's aim to the near side of the body.") SENCHA_MIN(0)
                float distance = 1.0f,
        SENCHA_ARG("frequency") SENCHA_LABEL("Frequency")
            SENCHA_DESCRIPTION("How quick the spring is, in hertz, whatever the body weighs.") SENCHA_MIN(0.1)
                float frequency = 5.0f,
        SENCHA_ARG("damping") SENCHA_LABEL("Damping")
            SENCHA_DESCRIPTION("1 settles without overshoot; less swings, more is slower.") SENCHA_MIN(0)
                float damping = 1.0f,
        SENCHA_ARG("max_force") SENCHA_LABEL("Force")
            SENCHA_DESCRIPTION("The most it pulls and pushes with, in newtons.") SENCHA_MIN(0) float maxForce = 1500.0f,
        SENCHA_ARG("max_torque") SENCHA_LABEL("Torque")
            SENCHA_DESCRIPTION("The most it turns with, in newton metres.") SENCHA_MIN(0) float maxTorque = 200.0f,
        SENCHA_ARG("break_distance") SENCHA_LABEL("Break distance")
            SENCHA_DESCRIPTION("It is let go when it stays this many metres from where it is held.") SENCHA_MIN(0)
                float breakDistance = 1.0f,
        SENCHA_ARG("heaviest_mass") SENCHA_LABEL("Heaviest")
            SENCHA_DESCRIPTION("Kilograms; a heavier body is refused.") SENCHA_MIN(0) float heaviestMass = 100.0f,
        SENCHA_ARG("reach") SENCHA_LABEL("Reach")
            SENCHA_DESCRIPTION("Metres from the carrier's aim to the nearest side of the body.") SENCHA_MIN(0)
                float reach = 3.0f);

    SENCHA_VERB("carry.drop")
    SENCHA_LABEL("Let go")
    SENCHA_PHRASE("Have {carrier} let go of what it carries")
    SENCHA_CATEGORY("Physics")
    SENCHA_REFUSES("not_carrying")
    SENCHA_DESCRIPTION("Lets go of what the carrier carries. It keeps the motion it had.")
    VerbRefusal<CarryRefusal> Drop(
        SENCHA_TARGET("carrier") SENCHA_LABEL("Carrier") EntityId carrier,
        SENCHA_ARG("throw_speed") SENCHA_LABEL("Throw speed")
            SENCHA_DESCRIPTION("Metres a second added along the carrier's aim.") SENCHA_MIN(0) float throwSpeed = 0.0f);

    SENCHA_QUERY("carry.carrying")
    SENCHA_LABEL("Carrying")
    SENCHA_PHRASE("{carrier} is carrying something")
    SENCHA_CATEGORY("Physics")
    SENCHA_DESCRIPTION("Whether the carrier carries anything.")
    bool Carrying(SENCHA_ARG("carrier") SENCHA_LABEL("Carrier") EntityId carrier) const;

    SENCHA_QUERY("carry.body")
    SENCHA_LABEL("Carried body")
    SENCHA_PHRASE("what {carrier} carries")
    SENCHA_CATEGORY("Physics")
    SENCHA_DESCRIPTION("What the carrier carries; unavailable when that is nothing.")
    std::optional<EntityId> Body(SENCHA_ARG("carrier") SENCHA_LABEL("Carrier") EntityId carrier) const;

    [[nodiscard]] const World& AuthoredWorld() const { return *Entities; }

private:
    [[nodiscard]] CarryRefusal WhyNot(EntityId carrier, EntityId body, float heaviestMass) const;

    World* Entities;
    PhysicsWorld* Physics;
    const BodyCarrySystem* Carries;
};

#if !defined(SENCHA_CODEGEN)
#  include <carry/CarryVerbs.sencha.h>
#endif
