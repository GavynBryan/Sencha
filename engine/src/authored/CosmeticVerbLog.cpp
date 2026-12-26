#include <authored/CosmeticVerbLog.h>

#include <ecs/World.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/identity/PersistentIdMint.h>

#include <utility>

AuthoredArguments WithPlacedIdentities(const World* world, const AuthoredArguments& arguments)
{
    AuthoredArguments placed = arguments;
    if (world == nullptr)
        return placed;
    for (std::size_t slot = 0; slot < placed.Size(); ++slot)
    {
        AuthoredValue value = placed.At(slot);
        value.ReplaceEntities([&](EntityId entity) {
            return world->IsAlive(entity) && HasAuthoredPersistentId(*world, entity)
                ? AuthoredValue::PersistentEntity(world->TryGet<PersistentIdComponent>(entity)->Id)
                : AuthoredValue::Entity(entity);
        });
        placed.Set(slot, std::move(value));
    }
    return placed;
}

void CosmeticVerbLog::Record(const World* world, VerbId verb, const AuthoredArguments& arguments, std::uint64_t tick,
                             const GravityFrame& gravityFrame)
{
    if (Entries.size() >= kCapacity)
        ++Refused;
    else
        Entries.push_back({ verb, WithPlacedIdentities(world, arguments), tick, gravityFrame });
}

std::uint64_t CosmeticVerbLog::TakeRefused()
{
    return std::exchange(Refused, 0);
}
