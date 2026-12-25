#include "LogicGraphMemory.h"
#include "LogicGraphWire.h"

#include <core/logging/Logger.h>
#include <logic/graph/LogicGraphSystem.h>
#include <world/identity/PersistableRef.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>

// How LogicGraphSystem tells other machines how far each graph has got, and follows it on them.

namespace
{
// Every fact is read again once in this many frames: an entity it names may have come, or come back as another.
constexpr std::uint64_t kFollowAgainFrames = 16;

AuthoredValue NameOfGraphEntity(const World& world, EntityId entity)
{
    const PersistentEntityId identity = PersistableRefOf(world, entity).Target;
    return identity.IsValid() ? AuthoredValue::PersistentEntity(identity) : AuthoredValue::Entity(entity);
}

EntityId EntityNamed(const World& world, const AuthoredValue& name)
{
    EntityId entity;
    PersistentEntityId identity;
    return name.TryGetPersistentEntity(identity) ? FindEntity(world, identity).Entity
        : name.TryGetEntity(entity)              ? entity
                                                 : EntityId{};
}
} // namespace

void LogicGraphSystem::NameFacts(const NetWireNames& names, const NetZoneOfEntity& zoneOf, std::uint64_t tick,
                                 NetFactPublisher& facts)
{
    std::array<std::byte, kNetMaxFactBytes> scratch;
    for (const std::unique_ptr<Placed>& placed : Graphs)
    {
        const LogicGraphRun& run = placed->Run;
        if (Following || !run.IsStarted() || run.Parts.front().Is == LogicPartRun::Status::Idle
            || !Entities.IsAlive(run.Self))
            continue;
        const NetFactKey key{ .Kind = kLogicGraphFact, .Id = PackEntity(run.Self) };
        const ZoneId zone = zoneOf(run.Self);
        if (facts.Keep(key, zone, run.Changes))
            continue;
        NetWriter writer(scratch);
        NetEncodeResult wrote = NetWriteAuthoredValue(writer, names, NameOfGraphEntity(Entities, run.Self), false);
        // No other machine has the entity it is on.
        if (wrote == NetEncodeResult::Unsendable)
            continue;
        std::uint32_t tooLong = 0;
        if (wrote == NetEncodeResult::Ok)
            wrote = WriteLogicGraphRun(run, tick, names, writer, tooLong);
        facts.Put(key, zone, run.Changes, wrote, writer.Written(), tooLong);
    }
}

void LogicGraphSystem::ForgetTold(Placed& placed)
{
    placed.ToldBy = 0;
    if (placed.Stored == nullptr || placed.Stored->Graph == nullptr)
        return;
    ResetLogicGraphRun(placed.Run, placed.Stored->Graph, placed.Seed);
    // Until it is told, its own slots say what it would listen to.
    FillLogicGraphSlots(placed.Run, HostAt(Host.Clock.GetTickIndex(), 0.0), Scratch.Records);
    Scratch.Records.clear();
}

void LogicGraphSystem::FollowFact(const NetFactStore::Fact& fact, const NetWireNames& names, std::uint64_t tick)
{
    NetReader reader(fact.Bytes);
    AuthoredValue name;
    if (NetReadAuthoredValue(reader, names, name) != NetDecodeResult::Ok)
        return;
    const auto found = ByEntity.find(EntityNamed(Entities, name));
    if (found == ByEntity.end() || found->second->Run.Graph == nullptr)
        return;
    Placed& placed = *found->second;
    ResetLogicGraphRun(placed.Run, placed.Run.Graph, placed.Seed);
    placed.Run.Now = tick;
    const LogicGraphToldAs told = ReadLogicGraphRun(reader, names, placed.Run);
    if (told == LogicGraphToldAs::Read)
    {
        placed.ToldBy = fact.Key.Id;
        placed.Unreadable = false;
        return;
    }
    ForgetTold(placed);
    if (!std::exchange(placed.Unreadable, true))
        Log.Warn("logic graph '{}' on {}: {}", placed.Stored->Path, EntityNameForLog(Entities, placed.Run.Self),
                 told == LogicGraphToldAs::Malformed
                     ? "what the authority told of it cannot be read"
                     : "the authority compiled it otherwise, so how far it has got is not known here");
}

void LogicGraphSystem::Follow(const NetFactStore& facts, const NetWireNames& names, std::uint64_t tick)
{
    if (!Following)
        return;
    const std::span<const NetFactStore::Fact> told = facts.Of(kLogicGraphFact);
    for (const std::unique_ptr<Placed>& placed : Graphs)
    {
        placed->Run.Now = tick;
        if (placed->ToldBy != 0
            && !std::ranges::binary_search(told, placed->ToldBy, {}, [](const auto& fact) { return fact.Key.Id; }))
            ForgetTold(*placed);
    }
    const std::uint64_t from = LastTold;
    ++Follows;
    for (std::size_t i = 0; i < told.size(); ++i)
    {
        LastTold = std::max(LastTold, told[i].Version);
        if (told[i].Version > from || (Follows + i) % kFollowAgainFrames == 0)
            FollowFact(told[i], names, tick);
    }
}
