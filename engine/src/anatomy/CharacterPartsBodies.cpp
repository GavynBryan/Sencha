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
    const PhysicsBodyId capsule = Movers != nullptr ? Movers->BodyOf(world, character) : PhysicsBodyId{};
    const CharacterController* controller = world.TryGetIfRegistered<CharacterController>(character);
    if (!capsule.IsValid() || controller == nullptr)
    {
        found->second.Capsule = {};
        Simulation->SetCollisionFilter(body, kShotTargetCollision);
        return;
    }

    const std::uint32_t shots = CharacterCollision(world, *controller).Meets & CollisionChannels::Shot;
    CollisionFilter collision = Simulation->GetCollisionFilter(capsule);
    Simulation->SetCollisionFilter(body, { .Is = collision.Is, .Meets = shots });
    found->second.Capsule = shots != 0 ? capsule : PhysicsBodyId{};
    if (shots != 0)
    {
        collision.Meets &= ~CollisionChannels::Shot;
        Simulation->SetCollisionFilter(capsule, collision);
    }
}
