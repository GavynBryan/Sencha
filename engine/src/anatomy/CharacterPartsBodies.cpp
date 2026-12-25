#include <anatomy/CharacterPartsBodies.h>

#include <ecs/World.h>
#include <physics/CharacterMoverPool.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>
#include <physics/components/CharacterController.h>

PhysicsBodyId CharacterPartsBodies::Add(const World& world, EntityId character, BodyOfPartsDesc desc)
{
    if (Simulation == nullptr)
        return {};
    desc.UserData = PackEntity(character);
    const PhysicsBodyId body = Simulation->AddBodyOfParts(desc);
    if (body.IsValid())
    {
        ++Characters[character].Bodies;
        Settle(world, character, body);
    }
    return body;
}

void CharacterPartsBodies::Remove(EntityId character, PhysicsBodyId body)
{
    const auto found = Characters.find(character);
    if (Simulation == nullptr || found == Characters.end())
        return;
    Simulation->RemoveBody(body);
    if (--found->second.Bodies > 0)
        return;
    if (const PhysicsBodyId capsule = found->second.Capsule; capsule.IsValid())
    {
        // The capsule may be gone already, and then this finds nothing to change.
        CollisionFilter collision = Simulation->GetCollisionFilter(capsule);
        collision.Meets |= CollisionChannels::Shot;
        Simulation->SetCollisionFilter(capsule, collision);
    }
    Characters.erase(found);
}

void CharacterPartsBodies::Settle(const World& world, EntityId character, PhysicsBodyId body)
{
    const auto found = Characters.find(character);
    if (Simulation == nullptr || found == Characters.end())
        return;
    // The profile's own answer, since the capsule's is what this changes and in a seat there is no capsule.
    const CharacterController* controller = world.TryGetIfRegistered<CharacterController>(character);
    const CollisionFilter own = controller != nullptr ? CharacterCollision(world, *controller) : kShotTargetCollision;
    const std::uint32_t shots = own.Meets & CollisionChannels::Shot;
    Simulation->SetCollisionFilter(body, { .Is = own.Is, .Meets = shots });

    const PhysicsBodyId capsule = Movers != nullptr ? Movers->BodyOf(world, character) : PhysicsBodyId{};
    found->second.Capsule = shots != 0 ? capsule : PhysicsBodyId{};
    if (!found->second.Capsule.IsValid())
        return;
    CollisionFilter collision = Simulation->GetCollisionFilter(capsule);
    collision.Meets &= ~CollisionChannels::Shot;
    Simulation->SetCollisionFilter(capsule, collision);
}
