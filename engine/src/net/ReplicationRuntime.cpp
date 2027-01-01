#include <net/ReplicationRuntime.h>

#include <core/logging/Logger.h>
#include <ecs/World.h>
#include <ecs/WorldComponentSchema.h>
#include <net/NetReplicationComponents.h>
#include <world/RuntimeWorld.h>
#include <world/identity/PersistentEntityIndex.h>
#include <world/identity/PersistentIdComponent.h>
#include <zone/ZonePackageImporter.h>
#include <zone/ZoneStateMemory.h>
#include <zone/ZoneStateStore.h>

#include <algorithm>
#include <iterator>
#include <array>
#include <cassert>
#include <utility>
#include <vector>

namespace
{
    std::vector<PersistentEntityId> MemberIdsOf(const ZoneAccount& account)
    {
        std::vector<PersistentEntityId> ids;
        for (const std::vector<std::byte>& payload : account.Moved)
            if (const std::optional<PersistentEntityId> id = GainedMemberId(payload))
                ids.push_back(*id);
        std::ranges::sort(ids, {}, &PersistentEntityId::Value);
        return ids;
    }

    // What a client may remove of an account's absences: an entity replication has bound is the
    // snapshots' to move or destroy, and may only not have been moved out yet.
    ZoneAccount UnboundAbsences(const ZoneAccount& account, const World& world,
                                const ReplicationClientIdentity& bound)
    {
        ZoneAccount unbound;
        unbound.Moved = account.Moved;
        const PersistentEntityIndex* identities = world.TryGetResource<PersistentEntityIndex>();
        for (const PersistentEntityId id : account.Absent)
            if (identities == nullptr || !bound.TryFind(identities->TryResolve(id)).IsValid())
                unbound.Absent.push_back(id);
        return unbound;
    }

    // Takes out the members no reliable message can carry, which are refused for good rather than owed,
    // and returns how many.
    std::size_t RefuseUnsendable(ZoneAccount& account, std::vector<PersistentEntityId>& refused)
    {
        const std::size_t before = account.Moved.size();
        std::erase_if(account.Moved, [&](const std::vector<std::byte>& payload) {
            if (NetZoneAccountMemberFits(payload))
                return false;
            if (const std::optional<PersistentEntityId> id = GainedMemberId(payload))
                refused.push_back(*id);
            return true;
        });
        return before - account.Moved.size();
    }

    void ApplyAccountTo(RuntimeWorld& world, StoragePartitionId partition, const ZoneAccount& account,
                        const ReplicationClientIdentity& bound)
    {
        ::World& entities = world.Entities();
        const ZoneStateSerialization* serialization = entities.TryGetResource<ZoneStateSerialization>();
        (void)ApplyZoneAccount(entities, partition, UnboundAbsences(account, entities, bound),
                               serialization != nullptr ? serialization->Serializers : nullptr,
                               serialization != nullptr ? serialization->Context : nullptr);
    }

    // Folds one peer's costliest entity into the publish-wide list, keeping the
    // largest a single peer paid and never counting an entity twice.
    void MergeCost(std::array<SnapshotWriteResult::EntityCost,
                              SnapshotWriteResult::kCostliestTracked>& top,
                   const SnapshotWriteResult::EntityCost& cost)
    {
        for (SnapshotWriteResult::EntityCost& held : top)
        {
            if (held.Id != cost.Id)
                continue;
            held.Bits = std::max(held.Bits, cost.Bits);
            std::sort(top.begin(), top.end(),
                      [](const auto& a, const auto& b) {
                          if (a.Bits != b.Bits)
                              return a.Bits > b.Bits;
                          return a.Id.Value < b.Id.Value;
                      });
            return;
        }
        if (cost.Bits <= top.back().Bits && top.back().Bits != 0)
            return;
        top.back() = cost;
        std::sort(top.begin(), top.end(), [](const auto& a, const auto& b) {
            if (a.Bits != b.Bits)
                return a.Bits > b.Bits;
            return a.Id.Value < b.Id.Value;
        });
    }
}

void ReplicationRuntime::SetSnapshotBytes(std::size_t bytes)
{
    Budget = std::clamp(bytes, kNetMinSnapshotBytes, kNetMaxSnapshotBytes);
}

ReplicationRuntime::PublishStats ReplicationRuntime::Publish(
    NetSession& session, World& world, const ReplicationLayout& layout,
    std::uint64_t tick, const PeerCommandRuntime* commands,
    const RuntimeWorld* zones)
{
    PublishStats stats;
    if (session.Role() != NetSessionRole::Host)
        return stats;

    const std::vector<PeerId> peers = session.ConnectedPeers();

    // Peers that left between frames stop costing a baseline. Ahead of the
    // cadence gate rather than behind it, because a peer's memory should be
    // released when it leaves and not on whatever tick the next snapshot
    // happens to fall on. Done here rather than only on the leave event so a
    // missed event cannot leak.
    std::erase_if(Peers, [&peers](const auto& entry) {
        return std::find(peers.begin(), peers.end(), entry.first) == peers.end();
    });

    if (peers.empty())
        return stats;

    // Publishing is paced in simulation ticks, and the pace is held by
    // difference rather than by remainder: a frame that ran several ticks moves
    // the index by several, and a stride the index never lands on exactly would
    // silence this authority permanently. A tick behind the last publish is a
    // clock discontinuity (a reset, a rewound recording) and publishes.
    const std::uint32_t interval = std::max<std::uint32_t>(1, PublishInterval);
    if (HasPublished && tick >= LastPublishedTick
        && (tick - LastPublishedTick) < interval)
    {
        return stats;
    }
    LastPublishedTick = tick;
    HasPublished = true;

    // Sized to the largest budget rather than the current one, so changing the
    // budget mid-session does not reallocate and a lowered one simply uses less
    // of the same buffer.
    if (Scratch.size() < kNetPayloadKindBytes + kNetMaxSnapshotBytes)
        Scratch.resize(kNetPayloadKindBytes + kNetMaxSnapshotBytes);
    Scratch[0] = static_cast<std::byte>(NetPayloadKind::Snapshot);
    stats.BudgetBytes = Budget;

    // What the world looks like, and what moved since last time -- computed
    // once and read by every peer. The generation is this store's own count of
    // publishes, not the simulation tick: it has to increase on every pass and
    // the tick does not (a paused authority still publishes).
    Changes.Update(world, layout, Identity, ++Generation, zones);

    for (PeerId peer : peers)
    {
        ++stats.PeersServed;
        // A peer seen for the first time has no baseline, so its first
        // snapshot is full state. Nothing special-cases a join.
        ReplicationPeerState& baseline = Peers[peer];

        SnapshotWriteRequest request;
        request.Changes = &Changes;
        request.Layout = &layout;
        request.Peer = &baseline;
        request.OwnerPeer = peer.Value;
        request.Tick = tick;
        request.Sequence = baseline.NextSnapshotSequence();
        const NetPeerCommandBuffer* input = commands == nullptr ? nullptr : commands->Peer(peer);
        if (input != nullptr)
        {
            request.CommandAck = input->RanThrough();
            request.LeastLead = input->LeastLead();
        }
        request.StreamedZones = StreamedZones_;

        // What this peer has proved it holds, before the difference against it
        // is computed. The bound on how far it may fall behind is the peer
        // state's own business.
        if (commands != nullptr)
            baseline.Acknowledge(commands->SnapshotAckFor(peer));

        // The subspan is the budget: what does not fit is deferred to a later
        // snapshot rather than failing this one.
        const SnapshotWriteResult written = ReplicationWriteSnapshot(
            request, std::span(Scratch).subspan(kNetPayloadKindBytes, Budget));
        stats.EntitiesDeferred += written.EntitiesDeferred;
        stats.EntitiesUnsendable += written.EntitiesUnsendable;
        stats.OldestDeferredSnapshots = std::max(stats.OldestDeferredSnapshots,
                                                 written.OldestDeferredSnapshots);
        stats.PeakSnapshotBytes =
            std::max(stats.PeakSnapshotBytes, written.BytesWritten);
        stats.DestroysDeferred += written.DestroysDeferred;
        stats.SeedingBytes += written.SeedingBits / 8;
        stats.DeltaBytes += written.DeltaBits / 8;
        // The most any one peer paid for an entity, not the sum: a world of
        // sixteen peers would otherwise report every entity as sixteen times
        // its size and rank them all identically.
        for (const SnapshotWriteResult::EntityCost& cost : written.Costliest)
        {
            if (cost.Bits == 0)
                break;
            MergeCost(stats.Costliest, cost);
        }
        if (!written.Ok)
        {
            // Nothing a world can do reaches here -- the writer fills to the
            // budget and reports the remainder -- so this is a malformed request
            // or a writer that disagreed with its own measurement. The peer
            // state is left untouched either way.
            continue;
        }

        const std::size_t total = kNetPayloadKindBytes + written.BytesWritten;
        if (!session.Send(peer, NetChannelKind::UnreliableSequenced,
                          std::span(Scratch).subspan(0, total)))
        {
            continue;
        }

        ++stats.SnapshotsSent;
        stats.BytesQueued += total;
    }

    Published = stats;
    return stats;
}

void ReplicationRuntime::ReportNotFinite(Logger& log, const ReplicationLayout& layout)
{
    // Half a second at the default rate, so a value that flickers is one episode.
    constexpr std::uint32_t kQuietPublishesToEnd = 15;
    if (NotFiniteReportedAt == Changes.Generation())
        return;
    NotFiniteReportedAt = Changes.Generation();

    for (const ReplicationChangeStore::NotFiniteComponent& bad : Changes.NotFinite())
    {
        const auto [episode, opened] =
            NotFiniteLogs.try_emplace({ bad.Entity.Value, bad.WireIndex }, RepeatedFailureLog{ kQuietPublishesToEnd });
        if (!episode->second.Record())
            continue;
        const EntityId entity = Identity.TryResolve(bad.Entity);
        log.Error("net: {} on net entity {} ({}:{}) holds a value that is not finite; peers keep the last good one, if any",
                  layout.At(bad.WireIndex)->Name, bad.Entity.Value, entity.Index, entity.Generation);
    }
    std::erase_if(NotFiniteLogs, [&](auto& episode) {
        const std::optional<RepeatedFailureLog::Episode> ended = episode.second.EndPeriod();
        if (ended)
            log.Info("net: {} on net entity {} is finite again, or gone, after {} publish(es)",
                     layout.At(episode.first.second)->Name, episode.first.first, ended->Periods);
        return ended.has_value();
    });
}

SnapshotApplyResult ReplicationRuntime::Apply(std::span<const std::byte> payload,
                                              World& world,
                                              const WorldComponentSchema& schema,
                                              const ReplicationLayout& layout,
                                              INetPrefabSpawner* prefabs,
                                              ClientPrediction* prediction,
                                              ReplicationInterpolation* interpolation,
                                              RuntimeWorld* zones)
{
    SnapshotApplyResult result;
    if (payload.size() < kNetPayloadKindBytes)
    {
        result.Error = SnapshotApplyError::Truncated;
        return result;
    }
    if (static_cast<NetPayloadKind>(payload[0]) != NetPayloadKind::Snapshot)
        return result;  // Another kind on the same channel; not ours, not an error.

    SnapshotApplyRequest request;
    request.Target = &world;
    request.Schema = &schema;
    request.Layout = &layout;
    request.Identity = &ClientMap;
    request.Prefabs = prefabs;
    request.Prediction = prediction;
    request.Interpolation = interpolation;
    request.Zones = zones;

    const SnapshotApplyResult applied =
        ReplicationApplySnapshot(request, payload.subspan(kNetPayloadKindBytes));
    // Only a snapshot this machine holds in full counts as one it holds. A
    // refused one carried something this build cannot read; a deferred one
    // named an authored entity the level has not produced yet. Acknowledging
    // either would raise the authority's floor past state that never landed,
    // and a floor only ever moves forward -- so the entity would stop being
    // described and the two would disagree about it for the session.
    if (applied.Complete())
    {
        AppliedTick = std::max(AppliedTick, applied.Tick);
        AppliedAcks.Observe(applied.Sequence);
    }
    // Held whether or not it was accepted: a refused snapshot is exactly the
    // one somebody wants to see the reason for.
    Applied = applied;
    return applied;
}

ReplicationRuntime::ZoneScopeStats ReplicationRuntime::PublishZoneScope(
    NetSession& session, std::span<const NetPeerZoneInterest> interest,
    RuntimeWorld* zones)
{
    ZoneScopeStats stats;
    if (session.Role() != NetSessionRole::Host)
        return stats;

    std::vector<std::byte> scratch;
    std::vector<ZoneId> revoking;
    // Built once per zone and shared by every peer granted it this call, with what a peer is then told:
    // every absent id, since one left out is not sent again, and the members sent or refused, since the
    // rest are owed.
    struct Granted
    {
        ZoneId Zone;
        NetZoneScopeUpdate Update;
        ZoneAccountIds Told;
        NetZoneAccountLeftOut Left;
        std::size_t Refused = 0;
    };
    std::vector<Granted> grants;
    const auto grantOf = [&](ZoneId zone) -> const Granted* {
        for (const Granted& granted : grants)
            if (granted.Zone == zone)
                return &granted;
        Granted granted{ zone, NetZoneScopeUpdate{ .Zone = zone, .Verb = NetZoneScopeVerb::Grant, .Account = {} },
                         {}, {}, 0 };
        if (zones != nullptr)
        {
            const RuntimeZoneRecord* record = zones->FindZone(zone);
            if (record == nullptr || record->State != RuntimeZoneLoadState::Resident)
                return nullptr;
            granted.Update.Account = AccountZone(zones->Entities(), record->StateScope, record->Partition);
            granted.Told.Absent = granted.Update.Account.Absent;
            granted.Refused = RefuseUnsendable(granted.Update.Account, granted.Told.Moved);
            granted.Left = NetFitZoneAccount(granted.Update, kNetZoneAccountBudgetBytes);
            const std::vector<PersistentEntityId> sent = MemberIdsOf(granted.Update.Account);
            granted.Told.Moved.insert(granted.Told.Moved.end(), sent.begin(), sent.end());
            std::ranges::sort(granted.Told.Moved, {}, &PersistentEntityId::Value);
        }
        return &grants.emplace_back(std::move(granted));
    };

    for (const PeerId peer : session.ConnectedPeers())
    {
        ReplicationPeerState& baseline = Peers[peer];
        NetZoneScope& scope = baseline.Zones();

        std::span<const ZoneId> wanted;
        for (const NetPeerZoneInterest& record : interest)
        {
            if (record.Peer == peer)
            {
                wanted = record.Zones;
                break;
            }
        }

        // The revoke pass binary-searches this. An unsorted or repeated list
        // does not fail here -- it quietly revokes rooms the peer wanted and
        // regrants them next frame, which reads as streaming thrash rather than
        // as a caller mistake. A relevance policy is a list of zones, so this is
        // the one thing a new policy can get wrong, and it says so where it is
        // written rather than where it hurts.
        assert(std::is_sorted(wanted.begin(), wanted.end(),
                              [](ZoneId a, ZoneId b) { return a.Value < b.Value; })
               && std::adjacent_find(wanted.begin(), wanted.end()) == wanted.end()
               && "a peer's interest set must be sorted by zone id and unique");

        const auto send = [&](const NetZoneScopeUpdate& update) {
            scratch.resize(NetZoneScopeUpdateBytes(update));
            const std::size_t size = NetEncodeZoneScopeUpdate(update, scratch);
            if (size == 0)
                return false;
            if (!session.Send(peer, NetChannelKind::ReliableOrdered,
                              std::span<const std::byte>(scratch).subspan(0, size)))
            {
                return false;
            }
            stats.BytesQueued += size;
            return true;
        };

        // Revokes are collected before they are applied, because dropping an
        // entry invalidates the walk over the same storage.
        revoking.clear();
        for (const NetZoneScope::Entry& held : scope.Entries())
        {
            const bool stillWanted = std::binary_search(
                wanted.begin(), wanted.end(), held.Zone,
                [](ZoneId a, ZoneId b) { return a.Value < b.Value; });
            if (!stillWanted)
                revoking.push_back(held.Zone);
        }

        // Revoked before granted, so a peer at its own residency cap is told
        // what it may let go before it is told to take more on.
        for (const ZoneId zone : revoking)
        {
            if (!send(NetZoneScopeUpdate{ .Zone = zone, .Verb = NetZoneScopeVerb::Revoke, .Account = {} }))
                continue;
            (void)scope.Revoke(zone);
            ++stats.Revokes;
        }

        for (const ZoneId zone : wanted)
        {
            if (!zone.IsValid() || scope.StateOf(zone) != NetZoneScopeState::None)
                continue;
            // Not yet resident here, so there is no account to give: granted
            // on a later call, once it is.
            const Granted* grant = grantOf(zone);
            if (grant == nullptr)
                continue;
            // Sent before the state moves: a grant the channel refused would
            // otherwise leave the authority believing a room is loading that
            // the peer was never told about, and nothing would ever say it
            // again.
            if (!send(grant->Update))
                continue;
            (void)scope.Grant(zone);
            scope.SetAccounted(zone, grant->Told);
            stats.AbsentLeftOut += grant->Left.Absent;
            stats.MovedLeftOut += grant->Left.Moved;
            stats.MovedRefused += grant->Refused;
            AccountsOwed = AccountsOwed || grant->Left.Moved > 0;
            ++stats.Grants;
        }
    }

    AccountTotals_.AbsentLeftOut += stats.AbsentLeftOut;
    AccountTotals_.MovedDeferred += stats.MovedLeftOut;
    AccountTotals_.MovedRefused += stats.MovedRefused;
    return stats;
}

ReplicationRuntime::ZoneScopeStats ReplicationRuntime::PublishZoneAccounts(NetSession& session,
                                                                         RuntimeWorld& zones)
{
    ZoneScopeStats stats;
    if (session.Role() != NetSessionRole::Host)
        return stats;
    ::World& world = zones.Entities();
    const PersistentEntityIndex* index = world.TryGetResource<PersistentEntityIndex>();
    const std::uint64_t churn = index != nullptr ? index->Changes() : 0;
    const std::vector<PeerId> peers = session.ConnectedPeers();
    if (churn == AccountChurn && !AccountsOwed && peers == AccountedPeers)
        return stats;
    AccountChurn = churn;
    AccountsOwed = false;
    AccountedPeers = peers;

    // What no grant gates: the persistent partition, and every resident zone
    // outside scope control.
    std::vector<ZoneId> unscoped{ kWorldSceneZone };
    std::vector<ZoneId> resident;
    zones.AppendResidentZones(resident);
    for (const ZoneId zone : resident)
        if (!std::ranges::binary_search(StreamedZones_, zone.Value, {}, &ZoneId::Value))
            unscoped.push_back(zone);

    // Each account once a call, however many peers hold it, and computed again only for a partition
    // whose identified entities changed since it was last computed.
    std::vector<std::pair<ZoneId, const ZoneAccountIds*>> current;
    const auto partitionOf = [&](ZoneId zone) -> std::optional<std::pair<ZoneStateScope, StoragePartitionId>> {
        if (zone == kWorldSceneZone)
            return std::pair{ zones.PersistentStateScope(), PersistentStoragePartition };
        const RuntimeZoneRecord* record = zones.FindZone(zone);
        if (record == nullptr || record->State != RuntimeZoneLoadState::Resident)
            return std::nullopt;
        return std::pair{ record->StateScope, record->Partition };
    };
    const auto currentOf = [&](ZoneId zone) -> const ZoneAccountIds* {
        for (const auto& [held, ids] : current)
            if (held == zone)
                return ids;
        const auto where = partitionOf(zone);
        if (!where.has_value())
            return nullptr;
        const auto [scope, partition] = *where;
        auto cached = std::ranges::find(AccountCache_, zone, &CachedAccount::Zone);
        if (cached == AccountCache_.end())
            cached = AccountCache_.insert(AccountCache_.end(), CachedAccount{ zone, {}, {}, 0, {} });
        const std::uint64_t changed = index != nullptr ? index->ChangedAt(partition) : churn;
        if (cached->Stamp == 0 || cached->Partition != partition || cached->Scope != scope || changed > cached->Stamp)
        {
            cached->Partition = partition;
            cached->Scope = scope;
            cached->Stamp = std::max<std::uint64_t>(churn, 1);
            cached->Ids = AccountIdsOf(world, scope, partition);
            ++stats.AccountsComputed;
        }
        return current.emplace_back(zone, &cached->Ids).second;
    };

    const auto byValue = &PersistentEntityId::Value;
    const ZoneAccountIds untold;
    std::vector<std::byte> scratch;
    // What changed since `told` goes out; returns what the peer has now been told.
    const auto tell = [&](PeerId peer, ZoneId zone, const ZoneAccountIds& now,
                          const ZoneAccountIds& told) -> std::optional<ZoneAccountIds> {
        std::vector<PersistentEntityId> added;
        std::ranges::set_difference(now.Moved, told.Moved, std::back_inserter(added), {}, byValue, byValue);
        std::vector<PersistentEntityId> left;
        std::ranges::set_difference(told.Moved, now.Moved, std::back_inserter(left), {}, byValue, byValue);
        ZoneAccountIds accounted{ .Absent = now.Absent, .Moved = {} };
        std::ranges::set_intersection(told.Moved, now.Moved, std::back_inserter(accounted.Moved), {}, byValue,
                                      byValue);
        if (added.empty() && left.empty() && now.Absent == told.Absent)
            return accounted;
        NetZoneScopeUpdate update{ .Zone = zone, .Verb = NetZoneScopeVerb::Account, .Account = {} };
        update.Account.Absent = now.Absent;
        update.Account.Left = std::move(left);
        update.Account.Moved = MovedMemberPayloads(world, partitionOf(zone)->first, added);
        // A member that could not be written has no payload, and is refused as one too large is.
        std::vector<PersistentEntityId> refused;
        std::ranges::set_difference(added, MemberIdsOf(update.Account), std::back_inserter(refused), {}, byValue,
                                    byValue);
        (void)RefuseUnsendable(update.Account, refused);
        // Members that do not fit stay unaccounted, so they go in a later message; absent ids left out are
        // counted and not sent again.
        const NetZoneAccountLeftOut fit = NetFitZoneAccount(update, kNetZoneAccountBudgetBytes);
        scratch.resize(NetZoneScopeUpdateBytes(update));
        const std::size_t size = NetEncodeZoneScopeUpdate(update, scratch);
        if (size == 0
            || !session.Send(peer, NetChannelKind::ReliableOrdered,
                             std::span<const std::byte>(scratch).subspan(0, size)))
        {
            AccountsOwed = true;
            return std::nullopt;
        }
        stats.BytesQueued += size;
        stats.AbsentLeftOut += fit.Absent;
        stats.MovedLeftOut += fit.Moved;
        stats.MovedRefused += refused.size();
        const std::vector<PersistentEntityId> sent = MemberIdsOf(update.Account);
        accounted.Moved.insert(accounted.Moved.end(), sent.begin(), sent.end());
        accounted.Moved.insert(accounted.Moved.end(), refused.begin(), refused.end());
        std::ranges::sort(accounted.Moved, {}, byValue);
        AccountsOwed = AccountsOwed || fit.Moved > 0;
        return accounted;
    };

    std::vector<ZoneId> held;
    for (const PeerId peer : peers)
    {
        NetZoneScope& scope = Peers[peer].Zones();
        held.clear();
        for (const NetZoneScope::Entry& entry : scope.Entries())
            held.push_back(entry.Zone);
        for (const ZoneId zone : held)
        {
            const ZoneAccountIds* now = currentOf(zone);
            const ZoneAccountIds* told = scope.AccountedOf(zone);
            if (now == nullptr || told == nullptr || *now == *told)
                continue;
            if (std::optional<ZoneAccountIds> accounted = tell(peer, zone, *now, *told))
                scope.SetAccounted(zone, std::move(*accounted));
        }

        scope.RetainUnscoped(unscoped);
        for (const ZoneId zone : unscoped)
        {
            const ZoneAccountIds* now = currentOf(zone);
            const ZoneAccountIds* told = scope.UnscopedAccountedOf(zone);
            if (now == nullptr || (told != nullptr && *now == *told))
                continue;
            if (std::optional<ZoneAccountIds> accounted = tell(peer, zone, *now, told != nullptr ? *told : untold))
                scope.SetUnscopedAccounted(zone, std::move(*accounted));
        }
    }
    std::erase_if(AccountCache_, [&](const CachedAccount& cached) {
        return std::ranges::find(current, cached.Zone, &std::pair<ZoneId, const ZoneAccountIds*>::first)
            == current.end();
    });
    AccountTotals_.AbsentLeftOut += stats.AbsentLeftOut;
    AccountTotals_.MovedDeferred += stats.MovedLeftOut;
    AccountTotals_.MovedRefused += stats.MovedRefused;
    return stats;
}

ReplicationRuntime::DesyncStats ReplicationRuntime::PublishDesync(
    NetSession& session, const ReplicationLayout& layout, std::uint64_t tick)
{
    DesyncStats stats;
    if (DesyncInterval == 0 || session.Role() != NetSessionRole::Host)
        return stats;

    // Paced by difference for the same reason publishing is: a frame that ran
    // several ticks moves the index by several, and a stride it never lands on
    // exactly would silence this for the rest of the session.
    if (HasProbed && tick >= LastDesyncTick
        && (tick - LastDesyncTick) < DesyncInterval)
    {
        return stats;
    }
    LastDesyncTick = tick;
    HasProbed = true;

    std::array<std::byte, kNetPayloadKindBytes + 1 + 8
                              + kNetMaxDesyncSamples * 16> scratch{};

    for (const PeerId peer : session.ConnectedPeers())
    {
        const auto held = Peers.find(peer);
        if (held == Peers.end())
            continue;

        NetBuildDesyncReport(Changes, layout, held->second, peer.Value,
                             held->second.DesyncCursor(), ProbeSamples);
        if (ProbeSamples.empty())
            continue;

        const std::size_t size = NetEncodeDesyncReport(tick, ProbeSamples, scratch);
        if (size == 0)
            continue;
        // Unreliable: a probe that arrives late has nothing to say about a
        // world that has moved on, and the next one asks again.
        if (!session.Send(peer, NetChannelKind::UnreliableSequenced,
                          std::span<const std::byte>(scratch).subspan(0, size)))
        {
            continue;
        }
        ++stats.Reports;
        stats.BytesQueued += size;
    }

    return stats;
}

NetDesyncResult ReplicationRuntime::CheckDesync(
    std::span<const std::byte> payload, const World& world,
    const ReplicationLayout& layout,
    const ReplicationInterpolation* interpolation, PeerId self,
    std::uint64_t* reportedTick)
{
    NetDesyncResult result;
    std::uint64_t tick = 0;
    std::vector<NetDesyncSample> samples;
    if (!NetDecodeDesyncReport(payload, tick, samples))
        return result;
    if (reportedTick != nullptr)
        *reportedTick = tick;
    return NetCheckDesyncReport(world, layout, ClientMap, interpolation,
                                self.Value, samples);
}

void ReplicationRuntime::SetStreamedZones(std::span<const ZoneId> zones)
{
    StreamedZones_.assign(zones.begin(), zones.end());
    std::sort(StreamedZones_.begin(), StreamedZones_.end(),
              [](ZoneId a, ZoneId b) { return a.Value < b.Value; });
    StreamedZones_.erase(
        std::unique(StreamedZones_.begin(), StreamedZones_.end()),
        StreamedZones_.end());
}

bool ReplicationRuntime::AcknowledgeZone(PeerId peer, ZoneId zone)
{
    const auto it = Peers.find(peer);
    if (it == Peers.end())
        return false;
    NetZoneScope& scope = it->second.Zones();
    if (scope.Acknowledge(zone))
        return true;
    if (!zone.IsValid() || std::ranges::binary_search(StreamedZones_, zone.Value, {}, &ZoneId::Value))
        return false;
    scope.ConfirmUngated(zone);
    return true;
}

bool ReplicationRuntime::MayBeToldOf(PeerId peer, ZoneId zone) const
{
    const auto known = Peers.find(peer);
    return known != Peers.end() && known->second.Zones().MayBeToldOf(zone, StreamedZones_);
}

void ReplicationRuntime::ReleaseRevokedZone(RuntimeWorld& world, ZoneId zone, INetPrefabSpawner* prefabs,
                                            ReplicationInterpolation* interpolation)
{
    const RuntimeZoneRecord* record = world.FindZone(zone);
    if (record == nullptr || record->State != RuntimeZoneLoadState::Resident)
        return;
    ::World& entities = world.Entities();
    const ZoneStateStore* store = entities.TryGetResource<ZoneStateStore>();
    const ZoneAccount* account = store != nullptr ? store->AccountOf(zone) : nullptr;
    const std::vector<PersistentEntityId> members =
        account != nullptr ? MemberIdsOf(*account) : std::vector<PersistentEntityId>{};
    const auto isMember = [&](EntityId entity) {
        const PersistentIdComponent* identity =
            entities.IsRegistered<PersistentIdComponent>() ? entities.TryGet<PersistentIdComponent>(entity) : nullptr;
        return identity != nullptr && std::ranges::binary_search(members, identity->Id.Value, {}, &PersistentEntityId::Value);
    };

    // An entity the level made here and replication only bound is kept, unbound: the next grant's account
    // removes it if it is absent by then, and a snapshot binds it again by its authored identity. Anything
    // else replication put here, or another zone's member the account made, nothing would ever name again.
    std::vector<std::pair<NetEntityId, bool>> releasing;
    for (const auto& [id, entity] : ClientMap.All())
        if (entities.IsAlive(entity) && entities.GetEntityPartition(entity) == record->Partition)
            releasing.emplace_back(id, !ClientMap.IsAuthoredBinding(id) || isMember(entity));
    std::ranges::sort(releasing, {}, [](const auto& entry) { return entry.first.Value; });
    for (const auto& [id, destroy] : releasing)
        (void)ReplicationReleaseClientEntity(ClientMap, id, entities, prefabs, interpolation, destroy);

    if (const PersistentEntityIndex* identities = entities.TryGetResource<PersistentEntityIndex>())
        for (const PersistentEntityId member : members)
            if (const EntityId entity = identities->TryResolve(member);
                entities.IsAlive(entity) && entities.GetEntityPartition(entity) == record->Partition)
                entities.DestroyEntity(entity);
}

void ReplicationRuntime::ApplyZoneScope(const NetZoneScopeUpdate& update, RuntimeWorld* world,
                                        INetPrefabSpawner* prefabs, ReplicationInterpolation* interpolation)
{
    ZoneStateStore* store = world != nullptr ? world->Entities().TryGetResource<ZoneStateStore>() : nullptr;
    switch (update.Verb)
    {
    case NetZoneScopeVerb::Account:
        if (store == nullptr)
            break;
        store->UpdateAccount(update.Zone, update.Account);
        if (update.Zone == kWorldSceneZone)
            ApplyAccountTo(*world, PersistentStoragePartition, update.Account, ClientMap);
        else if (const RuntimeZoneRecord* record = world->FindZone(update.Zone);
                 record != nullptr && record->State == RuntimeZoneLoadState::Resident)
            ApplyAccountTo(*world, record->Partition, update.Account, ClientMap);
        break;
    case NetZoneScopeVerb::Grant:
        (void)LocalScope.Grant(update.Zone);
        if (store != nullptr)
            store->RecordAccount(update.Zone, update.Account);
        break;
    case NetZoneScopeVerb::Revoke:
        (void)LocalScope.Revoke(update.Zone);
        if (world != nullptr)
            ReleaseRevokedZone(*world, update.Zone, prefabs, interpolation);
        if (store != nullptr)
            store->ForgetAccount(update.Zone);
        break;
    }
}

ReplicationRuntime::ZoneAckStats ReplicationRuntime::AcknowledgeResidentZones(
    NetSession& session, RuntimeWorld& world)
{
    ZoneAckStats stats;
    if (session.Role() != NetSessionRole::Client || !session.IsConnected())
        return stats;

    std::array<std::byte, 32> scratch{};

    // Collected before any of it is confirmed: acknowledging mutates the same
    // storage the walk is reading.
    std::vector<ZoneId> ready;
    for (const NetZoneScope::Entry& held : LocalScope.Entries())
    {
        if (held.State == NetZoneScopeState::Granted
            && world.IsZoneResident(held.Zone))
        {
            ready.push_back(held.Zone);
        }
    }

    const ZoneStateStore* store = world.Entities().TryGetResource<ZoneStateStore>();
    for (const ZoneId zone : ready)
    {
        // An import that ran before the grant arrived is put right before the
        // authority starts filling the zone, which it never does with absences.
        if (const ZoneAccount* account = store != nullptr ? store->AccountOf(zone) : nullptr)
            ApplyAccountTo(world, world.FindZone(zone)->Partition, *account, ClientMap);

        const std::size_t size = NetEncodeZoneAck(zone, scratch);
        if (size == 0)
            continue;
        // A client reaches its authority by sending to its own id, the same way
        // its input does. Reliable: a lost ack is a room the authority never
        // fills, and there is no next one to supersede it.
        if (!session.Send(session.LocalPeerId(), NetChannelKind::ReliableOrdered,
                          std::span<const std::byte>(scratch).subspan(0, size)))
        {
            continue;
        }
        // Marked only once the confirmation is actually queued, so a refused
        // send is retried next frame rather than leaving the authority waiting
        // on an ack that was never written.
        (void)LocalScope.Acknowledge(zone);
        ++stats.Acks;
        stats.BytesQueued += size;
    }

    // Zones no grant gates: confirmed once each, while resident.
    std::vector<ZoneId> resident;
    world.AppendResidentZones(resident);
    std::ranges::sort(resident, {}, &ZoneId::Value);
    std::erase_if(UngatedConfirmed_, [&](ZoneId zone) {
        return !std::ranges::binary_search(resident, zone.Value, {}, &ZoneId::Value);
    });
    for (const ZoneId zone : resident)
    {
        if (std::ranges::binary_search(StreamedZones_, zone.Value, {}, &ZoneId::Value)
            || std::ranges::binary_search(UngatedConfirmed_, zone.Value, {}, &ZoneId::Value))
            continue;
        const std::size_t size = NetEncodeZoneAck(zone, scratch);
        if (size == 0
            || !session.Send(session.LocalPeerId(), NetChannelKind::ReliableOrdered,
                             std::span<const std::byte>(scratch).subspan(0, size)))
            continue;
        UngatedConfirmed_.insert(std::ranges::upper_bound(UngatedConfirmed_, zone.Value, {}, &ZoneId::Value), zone);
        ++stats.Acks;
        stats.BytesQueued += size;
    }

    return stats;
}

const ReplicationPeerState* ReplicationRuntime::PeerBaseline(PeerId peer) const
{
    const auto it = Peers.find(peer);
    return it == Peers.end() ? nullptr : &it->second;
}

void ReplicationRuntime::ForgetPeer(PeerId peer)
{
    Peers.erase(peer);
}

void ReplicationRuntime::UnmarkClientEntities(World& world) const
{
    std::vector<std::pair<NetEntityId, EntityId>> named(ClientMap.All().begin(), ClientMap.All().end());
    std::ranges::sort(named, {}, [](const auto& entry) { return entry.first.Value; });
    for (const auto& [id, entity] : named)
        UnmarkReplicated(world, entity);
}

NetEntityId ReplicationRuntime::NameOf(EntityId entity) const
{
    const NetEntityId minted = Identity.TryFind(entity);
    return minted.IsValid() ? minted : ClientMap.TryFind(entity);
}

void ReplicationRuntime::Reset(World* world)
{
    if (world != nullptr)
        UnmarkClientEntities(*world);
    Identity = ReplicationAuthorityIdentity{};
    Changes.Reset();
    NotFiniteLogs.clear();
    NotFiniteReportedAt = 0;
    Generation = 0;
    Peers.clear();
    LocalScope.Clear();
    UngatedConfirmed_.clear();
    StreamedZones_.clear();
    AccountChurn = 0;
    AccountsOwed = false;
    AccountCache_.clear();
    AccountTotals_ = {};
    AccountedPeers.clear();
    ClientMap.Clear();
    Applied = SnapshotApplyResult{};
    AppliedTick = 0;
    AppliedAcks.Clear();
    LastPublishedTick = 0;
    LastDesyncTick = 0;
    HasProbed = false;
    HasPublished = false;
    Published = PublishStats{};
}
