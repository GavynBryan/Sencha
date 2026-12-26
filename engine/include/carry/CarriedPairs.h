#pragma once

#include <ecs/EntityId.h>
#include <physics/PhysicsTypes.h>

#include <span>
#include <vector>

class CharacterMoverPool;
class PhysicsWorld;
class World;

// A carrier and the physics body of what it carries.
struct CarriedPair
{
    EntityId Carrier{};
    PhysicsBodyId Body{};

    friend bool operator==(const CarriedPair&, const CarriedPair&) = default;
};

// Lets each carrier and what it carries pass through each other, and after it is let go until the two are apart.
// The same on every machine, whoever simulates the body.
class CarriedPairs
{
public:
    CarriedPairs(PhysicsWorld& physics, CharacterMoverPool* movers)
        : Physics(physics)
        , Movers(movers)
    {
    }

    [[nodiscard]] bool IsEmpty() const { return Passing.empty(); }
    // `carried` is every pair there is now. Once a tick, before the physics step.
    void Update(const World& world, std::span<const CarriedPair> carried);

private:
    struct PassingPair
    {
        CarriedPair Pair{};
        // The carrier's own body is made again when its shape changes, and the new one meets everything.
        PhysicsBodyId CarrierBody{};
    };

    [[nodiscard]] PhysicsBodyId BodyOf(const World& world, EntityId carrier) const;

    PhysicsWorld& Physics;
    CharacterMoverPool* Movers;
    std::vector<PassingPair> Passing;
};
