#pragma once

#include <carry/BodyCarry.h>
#include <carry/CarryEndedEvent.h>
#include <carry/CarryHold.h>
#include <carry/CarryReach.h>
#include <ecs/EntityId.h>
#include <math/geometry/3d/Aabb3d.h>
#include <physics/PhysicsConstraintTypes.h>
#include <physics/WayThroughLinks.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

class CharacterMoverPool;
class PhysicsWorld;
class ResponsesSystem;
class World;
struct BodySweep;
struct LinkCrossingEvent;
struct PhysicsContext;
struct ZoneResidencyContext;

// Holds what every BodyCarry names in front of its carrier (docs/gameplay/carrying.md). Runs
// before the physics step and before it lets the bodies of a leaving zone go.
class BodyCarrySystem
{
public:
    struct Services
    {
        PhysicsWorld* Physics = nullptr;
        CharacterMoverPool* Movers = nullptr;
        // Null where nothing hears that a carry ended.
        ResponsesSystem* Responses = nullptr;
    };

    // Seconds a body may stay past its break distance without coming nearer.
    static constexpr float BreakDelay = 0.5f;

    explicit BodyCarrySystem(const Services& services);
    ~BodyCarrySystem();

    BodyCarrySystem(const BodyCarrySystem&) = delete;
    BodyCarrySystem& operator=(const BodyCarrySystem&) = delete;

    void ZoneResidency(ZoneResidencyContext& ctx);
    void Physics(PhysicsContext& ctx);
    // Once the step's bodies and characters have gone through their links, before LinkTraversalSystem answers the
    // tick's crossings: keeps each hold's way to its body through the link between them.
    void FollowThroughLinks(const World& world, std::span<const BodySweep> bodies);

    // None for a carrier whose body is not held: it carries nothing, or the body is not here yet.
    [[nodiscard]] PhysicsConstraintId ConstraintOf(EntityId carrier) const;
    // `body` is in the simulation.
    [[nodiscard]] CarryReach ReachOf(const World& world, EntityId carrier, EntityId body) const;
    // The direction the carrier aims in, turned into the space of the body it carries by the way it is held; by the
    // way it would be taken up until it is.
    [[nodiscard]] Vec3d AimAsBodySees(const World& world, EntityId carrier, EntityId body) const;
    [[nodiscard]] std::size_t HeldCount() const { return Holds.size(); }

private:
    struct Hold
    {
        EntityId Carrier{};
        EntityId Body{};
        BodyCarry Seen{};
        PhysicsBodyId CarrierPhysics{};
        PhysicsBodyId BodyPhysics{};
        PhysicsConstraintId Constraint{};
        std::uint32_t CarrierSerial = 0;
        std::uint32_t BodySerial = 0;
        Aabb3d Bounds{};
        // Where the last step was to leave it.
        BodyTransform Target{};
        CarrySwing Swing{};
        CarryOrigin Origin{};
        Vec3d CarrierAsked = Vec3d::Zero(); // the velocity the carrier last asked for, a character's
        Vec3d CarrierPlace = Vec3d::Zero(); // where it was last tick
        Vec3d Velocity = Vec3d::Zero();     // what the body was last to go at
        float Mass = 0.0f;
        Vec3d Asked = Vec3d::Zero(); // where the aim would have it, which Target comes round to
        // The aperture between the carrier and the body, gone in by from the carrier's side. Everything else is in
        // the carrier's space.
        WayThroughLinks Way{};
        float Off = 0.0f;            // metres from Asked as the last step ended
        float Strained = 0.0f;       // seconds past the break distance
        bool Arrived = false;        // has been within it since it was taken
    };
    struct Passing
    {
        EntityId Carrier{};
        PhysicsBodyId CarrierPhysics{};
        PhysicsBodyId Body{};
    };
    // What a BodyCarry names, and whether that can never begin.
    struct Claim
    {
        EntityId Carrier{};
        EntityId Body{};
        bool Impossible = false;
    };

    void FollowMovers(PhysicsContext& ctx);
    void SettleClaims(World& world);
    void Refuse(World& world, const Claim& claim);
    void EndHolds(World& world, float dt);
    void BeginHolds(const World& world, float dt);
    void Begin(const World& world, EntityId carrier, const BodyCarry& carry, EntityId body, float dt);
    void Drive(const World& world, Hold& hold, float dt);
    // Gives the body the change in what it is to go at, as far as that is toward it, so that the spring
    // only brings back what has come off. Both in the body's space.
    void TakeAlong(PhysicsBodyId body, const Vec3d& before, const Vec3d& toGoAt);
    // Whether the component still asks for this hold; when it does not, nothing is told.
    [[nodiscard]] static bool StillAsked(const World& world, const Hold& hold);
    [[nodiscard]] std::optional<CarryEnd> WhyEnded(const World& world, Hold& hold, float dt) const;
    void End(World& world, const Hold& hold, CarryEnd reason);
    // Empties the carrier's component and tells whoever is still here.
    void Tell(World& world, EntityId carrier, EntityId body, CarryEnd reason);
    void Release(const Hold& hold);
    void PassThrough(const World& world, Hold& hold);
    void Follow(const World& world, Hold& hold, std::span<const LinkCrossingEvent> crossings,
                std::span<const BodySweep> bodies);
    void MeetAgainWhenApart(const World& world);
    [[nodiscard]] PhysicsBodyId PhysicsOf(const World& world, EntityId carrier) const;

    PhysicsWorld* Simulation;
    CharacterMoverPool* Movers;
    ResponsesSystem* Responses;
    std::vector<Hold> Holds; // sorted by carrier, which is the order endings are told in
    // Let go while they overlapped.
    std::vector<Passing> Overlapping;
    // Kept between ticks to spare an allocation each.
    std::vector<Claim> Claims;
    std::vector<Claim> Kept;
    std::vector<Claim> Refused;
    std::vector<LocalCollisionKey> CarrierWentIn;
};
