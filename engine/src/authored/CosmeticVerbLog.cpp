#include <authored/CosmeticVerbLog.h>

#include <ecs/World.h>
#include <world/identity/PersistentIdComponent.h>

#include <utility>

namespace
{
AuthoredValue NamedAsPlaced(const World& world, const AuthoredValue& value)
{
    EntityId entity;
    if (!value.TryGetEntity(entity) || !world.IsAlive(entity) || !world.IsRegistered<PersistentIdComponent>())
        return value;
    const PersistentIdComponent* placed = world.TryGet<PersistentIdComponent>(entity);
    return placed != nullptr && IsAuthoredPersistentEntityId(placed->Id) ? AuthoredValue::PersistentEntity(placed->Id)
                                                                         : value;
}
} // namespace

void CosmeticVerbLog::Record(const World* world, VerbId verb, const AuthoredArguments& arguments, std::uint64_t tick)
{
    if (Entries.size() >= kCapacity)
    {
        ++Refused;
        return;
    }
    CosmeticVerbRecord& record = Entries.emplace_back(CosmeticVerbRecord{ verb, arguments, tick });
    if (world == nullptr)
        return;
    for (std::size_t slot = 0; slot < arguments.Size(); ++slot)
        record.Arguments.Set(slot, NamedAsPlaced(*world, arguments.At(slot)));
}

std::uint64_t CosmeticVerbLog::TakeRefused()
{
    return std::exchange(Refused, 0);
}
