#include <authored/CosmeticVerbLog.h>

#include <ecs/World.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/identity/PersistentIdMint.h>

#include <utility>

namespace
{
// Its placed identity in place of an entity that has one.
AuthoredValue WithPlacedIdentity(const World& world, const AuthoredValue& value)
{
    EntityId entity;
    if (!value.TryGetEntity(entity) || !world.IsAlive(entity) || !HasAuthoredPersistentId(world, entity))
        return value;
    return AuthoredValue::PersistentEntity(world.TryGet<PersistentIdComponent>(entity)->Id);
}
} // namespace

void CosmeticVerbLog::Record(const World* world, VerbId verb, const AuthoredArguments& arguments, std::uint64_t tick,
                             const GravityFrame& gravityFrame)
{
    if (Entries.size() >= kCapacity)
    {
        ++Refused;
        return;
    }
    CosmeticVerbRecord& record = Entries.emplace_back(CosmeticVerbRecord{ verb, arguments, tick, gravityFrame });
    if (world == nullptr)
        return;
    for (std::size_t slot = 0; slot < arguments.Size(); ++slot)
        record.Arguments.Set(slot, WithPlacedIdentity(*world, arguments.At(slot)));
}

std::uint64_t CosmeticVerbLog::TakeRefused()
{
    return std::exchange(Refused, 0);
}
