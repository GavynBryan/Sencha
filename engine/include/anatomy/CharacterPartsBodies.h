#pragma once

#include <ecs/EntityId.h>
#include <physics/BodyParts.h>
#include <physics/PhysicsTypes.h>

#include <cstdint>
#include <unordered_map>

class CharacterMoverPool;
class PhysicsWorld;
class World;

// A World resource that makes and removes bodies of parts, and owns whether shots strike a character's capsule: they
// pass it from the character's first body here until its last has gone (docs/gameplay/anatomy.md).
class CharacterPartsBodies
{
public:
    CharacterPartsBodies() = default;
    CharacterPartsBodies(PhysicsWorld* simulation, const CharacterMoverPool* movers)
        : Simulation(simulation)
        , Movers(movers)
    {
    }

    // None when the physics world has no room.
    [[nodiscard]] PhysicsBodyId Add(const World& world, EntityId character, BodyOfPartsDesc desc);
    void Remove(EntityId character, PhysicsBodyId body);

    // Follows the character's profile, and a capsule that was made again.
    void Settle(const World& world, EntityId character, PhysicsBodyId body);

private:
    struct Character
    {
        std::uint32_t Bodies = 0;
        // The one shots pass for as long as there are bodies. None where the character's own profile already lets
        // shots through.
        PhysicsBodyId Capsule{};
    };

    PhysicsWorld* Simulation = nullptr;
    const CharacterMoverPool* Movers = nullptr;
    std::unordered_map<EntityId, Character, EntityIdHash> Characters;
};
