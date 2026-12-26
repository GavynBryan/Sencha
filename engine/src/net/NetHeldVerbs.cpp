#include <net/NetHeldVerbs.h>

#include <authored/HeldLeases.h>
#include <authored/VerbDispatcher.h>
#include <core/logging/Logger.h>
#include <ecs/World.h>
#include <net/NetCosmeticVerb.h>

#include <algorithm>
#include <array>
#include <cstddef>

void NetNameHeldVerbs(std::span<const HeldLease> held, const VerbRegistry& verbs, const NetWireNames& names,
                      const NetZoneOfEntity& zoneOf, NetFactPublisher& facts)
{
    std::array<std::byte, kNetMaxFactBytes> scratch;
    for (const HeldLease& hold : held)
    {
        if (hold.ToRelay == nullptr)
            continue;
        const NetFactKey key{ .Kind = kNetHeldVerbFact, .Id = hold.Order };
        const ZoneId zone = zoneOf(hold.Owner.Entity);
        if (facts.Keep(key, zone, hold.Taken))
            continue;
        NetWriter writer(scratch);
        const VerbDefinition* definition = verbs.Get(hold.Lease);
        // No gravity frame: what a lease shows falls as what it is on does, and that is replicated.
        const NetEncodeResult wrote = definition != nullptr
            ? NetEncodeCosmeticVerb(*definition, *hold.ToRelay, GravityFrame{}, names, writer)
            : NetEncodeResult::Unsendable;
        facts.Put(key, zone, hold.Taken, wrote, writer.Written());
    }
}

void NetHeldVerbPresenter::TakeAsTold(const NetFactStore::Fact& fact, VerbDispatcher& verbs, const NetWireNames& names,
                                      const PresentedHoldName& name)
{
    NetCosmeticVerb verb;
    CompiledVerbBinding binding;
    const NetDecodeResult read = NetDecodeCosmeticVerb(fact.Bytes, names, verb);
    if (read == NetDecodeResult::Absent)
        return;
    // At no tick, which is this machine's own now: the authority's says nothing of the clock effects are timed by here.
    if (read == NetDecodeResult::Ok
        && NetBindCosmeticVerb(verb, VerbKind::Lease, verbs.Registry(), binding) == VerbAdmission::Accepted)
        Holds.Take(verbs, name, binding, {}, { .Producer = name.Of, .Scope = AuthoredScope::Cosmetic });
    else
        Holds.Refuse(verbs, name);
}

void NetHeldVerbPresenter::ReportRefused(Logger& log)
{
    const RepeatedFailureLog::Report report = Refusing.EndPeriod(RefusedNow());
    if (report.Started)
        log.Warn("net: the authority holds something this machine cannot show; net_status counts them");
    if (report.Ended)
        log.Info("net: the authority holds nothing any more that this machine cannot show");
}

void NetHeldVerbPresenter::Present(World& world, VerbDispatcher& verbs, const NetWireNames& names,
                                   const NetFactStore& facts, std::uint64_t tick)
{
    const std::span<const NetFactStore::Fact> told = facts.Of(kNetHeldVerbFact);
    if (told.empty() && Holds.Count() == 0)
        return;
    if (!world.IsAlive(Holder))
        Holder = world.CreateEntity();
    Holds.BeginPass(tick);
    std::uint64_t newest = LastTold;
    for (const NetFactStore::Fact& fact : told)
    {
        const PresentedHoldName name{ .Of = Holder, .What = fact.Key.Id };
        // Told again, it was taken again with other arguments.
        if (fact.Version > LastTold || !Holds.Keep(verbs, world, name))
            TakeAsTold(fact, verbs, names, name);
        newest = std::max(newest, fact.Version);
    }
    LastTold = newest;
    Holds.EndPass(verbs, { .Producer = Holder, .Scope = AuthoredScope::Cosmetic });
    if (told.empty())
        world.DestroyEntity(Holder);
}
