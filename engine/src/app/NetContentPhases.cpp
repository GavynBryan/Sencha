#include "NetContentPhases.h"

#include <app/Engine.h>
#include <authored/VerbDispatcher.h>
#include <core/logging/Logger.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <logic/graph/LogicGraphSystem.h>
#include <net/NetAuthoredValue.h>
#include <net/NetCosmeticRelay.h>
#include <net/NetHeldVerbs.h>
#include <net/NetStats.h>
#include <net/NetReplicationComponents.h>
#include <time/SimClock.h>
#include <world/RuntimeWorld.h>
#include <world/identity/PersistableRef.h>

namespace
{
static_assert(kNetHeldVerbFact != kLogicGraphFact);

NetWireNames WireNamesOf(Engine& engine)
{
    const ReplicationRuntime& replication = engine.Replication();
    const World& world = engine.World().Entities();
    return {
        .Tags = world.TryGetResource<GameplayTagRegistry>(),
        .IdOf = [&replication](EntityId entity) { return replication.AuthorityEntities().TryFind(entity); },
        .WillBeNamed = [&world](EntityId entity) { return IsReplicated(world, entity); },
        .EntityOf = [&replication](NetEntityId id) { return replication.ClientEntities().TryResolve(id); },
        .Find = [&world](PersistentEntityId identity) { return FindEntity(world, identity); },
    };
}

void PublishCosmetics(Engine& engine, NetSession& session, const VerbRegistry& verbs, const NetWireNames& names,
                      const FixedSimulationLoop& clock, Logger& log)
{
    const NetCosmeticRelay::PublishStats sent = engine.Cosmetics().Publish(
        session, verbs, names, { .Index = clock.GetTickIndex(), .SecondsPerTick = clock.GetFixedDt() });
    if (sent.Messages > 0)
        engine.NetTraffic().RecordOut(NetTrafficKind::Cosmetic, sent.BytesQueued, sent.Messages);
    engine.Cosmetics().ReportLosses(log);
}

void PublishLastingFacts(Engine& engine, NetSession& session, const VerbDispatcher& verbs, const NetWireNames& names,
                         std::uint64_t tick, double seconds, Logger& log)
{
    NetFactPublisher& facts = engine.LastingFacts().Publishing;
    const NetZoneOfEntity zoneOf = [&](EntityId entity) { return engine.World().ZoneOf(entity).value_or(ZoneId{}); };
    facts.BeginPass(seconds);
    NetNameHeldVerbs(verbs.HeldNow(), verbs.Registry(), names, zoneOf, facts);
    if (LogicGraphSystem* graphs = engine.Schedule().Get<LogicGraphSystem>())
        graphs->NameFacts(names, zoneOf, tick, facts);
    facts.EndPass();
    const NetFactPublisher::PublishStats sent = facts.Publish(
        session, [&](PeerId peer, ZoneId zone) { return engine.Replication().MayBeToldOf(peer, zone); });
    if (sent.Messages > 0)
        engine.NetTraffic().RecordOut(NetTrafficKind::Fact, sent.BytesQueued, sent.Messages);
    facts.ReportUntold(log);
}
} // namespace

void PublishContent(Engine& engine, NetSession& session, const FixedSimulationLoop& clock, double seconds, Logger& log)
{
    const VerbDispatcher* verbs = engine.TryVerbs();
    if (verbs == nullptr)
        return;
    const NetWireNames names = WireNamesOf(engine);
    PublishCosmetics(engine, session, verbs->Registry(), names, clock, log);
    PublishLastingFacts(engine, session, *verbs, names, clock.GetTickIndex(), seconds, log);
}

bool ReceiveContent(Engine& engine, NetSessionRole role, std::span<const std::byte> payload, double tickSeconds,
                    Logger& log)
{
    if (role != NetSessionRole::Client || engine.TryVerbs() == nullptr)
        return false;
    switch (static_cast<NetPayloadKind>(payload.front()))
    {
    case NetPayloadKind::CosmeticVerb:
        if (!engine.Cosmetics().Receive(
                payload, *engine.TryVerbs(), WireNamesOf(engine),
                { .Index = engine.Replication().AppliedSnapshot(), .SecondsPerTick = tickSeconds }))
            log.Warn("net: the authority sent cosmetic verbs this build cannot read");
        return true;
    case NetPayloadKind::LastingFacts:
        if (!engine.LastingFacts().Told.Receive(payload))
            log.Warn("net: the authority sent holds or logic graphs this build cannot read");
        return true;
    default: return false;
    }
}

void FollowContent(Engine& engine, Logger& log)
{
    VerbDispatcher* verbs = engine.TryVerbs();
    if (verbs == nullptr)
        return;
    const NetWireNames names = WireNamesOf(engine);
    const std::uint64_t tick = engine.Replication().AppliedSnapshot();
    NetLastingFactState& facts = engine.LastingFacts();
    facts.HeldVerbs.Present(engine.World().Entities(), *verbs, names, facts.Told, tick);
    facts.HeldVerbs.ReportRefused(log);
    if (LogicGraphSystem* graphs = engine.Schedule().Get<LogicGraphSystem>())
        graphs->Follow(facts.Told, names, tick);
}

void ForgetToldContent(Engine& engine, Logger& log)
{
    engine.LastingFacts().Publishing.Reset();
    engine.LastingFacts().Told.Clear();
    FollowContent(engine, log);
}
