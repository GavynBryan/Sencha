#pragma once

#include <core/logging/RepeatedFailureLog.h>
#include <net/NetSession.h>
#include <net/NetSpawnPrefab.h>
#include <net/PeerCommandRuntime.h>
#include <net/NetDesyncProbe.h>
#include <net/ReplicationChangeStore.h>
#include <net/ReplicationSnapshot.h>
#include <zone/ZoneStateScope.h>

#include <array>
#include <cstdint>
#include <map>
#include <unordered_map>
#include <utility>
#include <vector>

class Logger;
class RuntimeWorld;
class World;
class WorldComponentSchema;

// One peer's interest set: the zones it should be holding open. Computed by
// whatever owns streaming policy; replication only ever compares it against
// what that peer already has.
//
// This is the whole relevance surface. A policy is whatever produces the list,
// and adding one never means touching a payload kind, an encoder, a channel, or
// the snapshot writer:
//
//   - who is near what      NetZoneStreaming, from what each peer drives
//   - how far that reaches  HopCount and Radius, per zone, through the graph's
//                           streaming overrides -- already data
//   - always relevant       add the zone to every peer's list
//   - same-zone only        pass the focus zone alone
//   - a rule of your own    build your own spans and pass those instead
//
// `Zones` must be sorted ascending and free of duplicates. The reconcile
// binary-searches it, and an unsorted list does not fail -- it revokes rooms the
// peer wanted and regrants them next frame, which reads as streaming thrash
// rather than as a caller mistake. Asserted where it is read.
//
// See test/runtime/ZoneRelevancePolicyTests.cpp, which holds this claim to
// three policies written entirely outside net/.
struct NetPeerZoneInterest
{
    PeerId Peer;
    std::span<const ZoneId> Zones;
};

// Ticks between snapshots out of the box: 30Hz against a 60Hz simulation. The
// rate a snapshot is worth sending at is set by how fast a player can perceive
// a change, not by how fast the world is stepped, and the interpolation buffer
// covers the difference. Halving the rate halves the authority's outbound bill
// per peer, which is the term that decides how many players fit.
inline constexpr std::uint32_t kNetDefaultSnapshotInterval = 2;

// The most one snapshot can be: the largest message the unreliable channel
// fragments. An entity is written whole or not at all, so this also bounds the
// largest entity a peer can be sent.
inline constexpr std::size_t kNetMaxSnapshotBytes =
    kNetMaxUnreliableMessageBytes - kNetPayloadKindBytes;
// What one snapshot may fill unless `net.snapshot_bytes` says otherwise: four
// datagrams, so about 140 KB/s per peer at the default 30 Hz. It is the ceiling
// a peer being seeded is filled to; a peer that is up to date is sent only what
// moved. What does not fit is deferred to the next snapshot.
inline constexpr std::size_t kNetDefaultSnapshotBytes =
    4 * kNetMaxUnreliableFragmentPayloadBytes - kNetPayloadKindBytes;

// Smallest budget worth offering. Below roughly this a snapshot is envelope and
// little else, and entities start failing to fit one at a time.
inline constexpr std::size_t kNetMinSnapshotBytes = 128;

//=============================================================================
// ReplicationRuntime
//
// The session-facing half of replication: it owns what has to persist between
// frames -- the authority's identity mint, one baseline per connected peer, and
// a client's map of what it has been told about -- and turns that into
// snapshots leaving and snapshots arriving.
//
// Everything below it is pure. This is where per-peer state lives, so it is
// also where a peer joining or leaving is handled: a new peer starts with no
// baseline and therefore gets full state, and a departed one's baseline is
// released rather than kept against a peer that will never ack again.
//=============================================================================
class ReplicationRuntime
{
public:
    struct PublishStats
    {
        std::uint32_t PeersServed = 0;
        std::uint32_t SnapshotsSent = 0;
        std::size_t BytesQueued = 0;
        // Summed over the peers served. Deferred entities are the budget doing
        // its job and are only worth watching as a trend; unsendable ones are
        // never worth anything but a fix, since nothing about them can reach the
        // peer at all.
        std::uint32_t EntitiesDeferred = 0;
        std::uint32_t EntitiesUnsendable = 0;
        // The longest any one entity has waited to be carried to a peer that is
        // owed it, in snapshots, across all peers served. This is the number
        // that says whether deferral is a busy moment or a queue that is not
        // draining.
        std::uint32_t OldestDeferredSnapshots = 0;
        // The fullest snapshot written, against the budget it was written to.
        // Occupancy well under the budget with entities still deferred means
        // something other than bytes is doing the limiting.
        std::size_t PeakSnapshotBytes = 0;
        std::size_t BudgetBytes = 0;
        // Destroys that did not fit. Owed until confirmed either way, but a
        // number that stays up means a sweep is draining slower than it grows.
        std::uint32_t DestroysDeferred = 0;
        // What the bytes bought, summed over the peers served: entities a peer
        // had confirmed nothing about, against differences from what it holds.
        // A body that is still mostly seeding seconds after a join is a peer
        // that is not converging, which used to look like plain bandwidth.
        std::size_t SeedingBytes = 0;
        std::size_t DeltaBytes = 0;
        // The costliest few entities of this publish, largest first, taking the
        // most any one peer paid for each. Bounded and deliberately small: it
        // answers "which entity is eating the budget" without a capture format,
        // a file, or a viewer.
        std::array<SnapshotWriteResult::EntityCost,
                   SnapshotWriteResult::kCostliestTracked> Costliest{};
    };

    // Authority side. Writes one snapshot per connected peer and queues it on
    // the unreliable channel: a snapshot that arrives late is worthless, since
    // the next one supersedes it, so there is nothing to gain from resending.
    // `commands` supplies each peer's acknowledgement -- how far the authority
    // has got through that peer's input -- so a snapshot tells a client both
    // what the world is and which of the client's own guesses it accounts for.
    // Null acknowledges nothing, which is right for a recording.
    //
    // Called every frame; whether it publishes is its own business (see
    // SetPublishInterval). Peer bookkeeping happens on every call regardless of
    // cadence, so a peer that leaves stops costing memory at once.
    //
    // `zones` is what tells the change store which zone each entity is resident
    // in. Null on a world with no partition runtime, where every entity is
    // persistent.
    PublishStats Publish(NetSession& session, World& world,
                         const ReplicationLayout& layout, std::uint64_t tick,
                         const PeerCommandRuntime* commands = nullptr,
                         const RuntimeWorld* zones = nullptr);

    // Authority, after Publish: logs once when an entity's component stops being
    // sent for a value that is not finite, and once when that ends.
    void ReportNotFinite(Logger& log, const ReplicationLayout& layout);

    //-------------------------------------------------------------------------
    // Zone scope
    //
    // Which rooms each peer is holding open. Kept here because it is per-peer
    // replication state and this is where per-peer replication state lives; the
    // policy that decides what a peer is interested in is somebody else's, and
    // arrives as a list of zones.
    //-------------------------------------------------------------------------

    struct ZoneScopeStats
    {
        std::uint32_t Grants = 0;
        std::uint32_t Revokes = 0;
        std::size_t BytesQueued = 0;
        // What grants' accounts left out to fit one reliable message: absent
        // ids the peer's import will make, and members it will not.
        std::size_t AbsentLeftOut = 0;
        std::size_t MovedLeftOut = 0;
        // Members no reliable message can carry, or that could not be written:
        // never sent, and not owed.
        std::size_t MovedRefused = 0;
        // Zone accounts computed afresh, as against reused because nothing identified in their
        // partition changed.
        std::uint32_t AccountsComputed = 0;
    };

    // Brings every connected peer's scope into agreement with its interest set,
    // sending only the differences.
    //
    // A peer with no entry in `interest` is interested in nothing and has
    // everything revoked. Default deny rather than default keep: a caller that
    // forgot a peer leaves it holding rooms nobody is near, and the failure of
    // the opposite default -- a peer quietly retaining the whole world -- is
    // exactly the one this mechanism exists to prevent.
    //
    // Each interest list must be sorted ascending and free of duplicates, which
    // is what a zone demand set already is.
    //
    // With `zones`, a zone is granted once resident here, with its account
    // (AccountZone); without, at once and with none.
    ZoneScopeStats PublishZoneScope(NetSession& session,
                                    std::span<const NetPeerZoneInterest> interest,
                                    RuntimeWorld* zones = nullptr);

    // Keeps what each peer was told of each account current, sending an account
    // verb where it changed: for every granted zone, and for what no grant gates
    // (the persistent partition and zones outside scope control). Cheap when no
    // identified entity was made, destroyed or moved and no peer joined. A grant's
    // members that did not fit are owed, and go one message a zone a frame.
    ZoneScopeStats PublishZoneAccounts(NetSession& session, RuntimeWorld& zones);

    // What grants and account verbs have left out over the session: absent ids
    // not sent (those peers' imports make the entities), members sent a frame
    // or more later, and members refused for good.
    struct ZoneAccountTotals
    {
        std::size_t AbsentLeftOut = 0;
        std::size_t MovedDeferred = 0;
        std::size_t MovedRefused = 0;

        friend bool operator==(const ZoneAccountTotals&, const ZoneAccountTotals&) = default;
    };
    [[nodiscard]] const ZoneAccountTotals& AccountTotals() const { return AccountTotals_; }

    // Which zones scope control applies to: everything the streaming manifest
    // names. Replaces whatever was set; empty means no zone is gated.
    //
    // Necessary because residency and streaming are not the same thing. A map
    // loaded whole is one resident zone that no policy names, so nothing would
    // ever compute interest for it and nothing would ever grant it -- and a
    // snapshot writer that gated it would withhold the entire level from every
    // peer forever. Declared rather than inferred, because "nobody has granted
    // this yet" and "nobody ever will" look identical from inside the writer.
    void SetStreamedZones(std::span<const ZoneId> zones);
    [[nodiscard]] std::span<const ZoneId> StreamedZones() const
    {
        return StreamedZones_;
    }

    // A peer reports it has finished loading a zone: one it was granted, or one
    // outside scope control, which confirms it (NetZoneScope::ConfirmUngated).
    // False when it names a zone under scope control it was never granted, which
    // is a peer claiming a room nobody offered it.
    [[nodiscard]] bool AcknowledgeZone(PeerId peer, ZoneId zone);
    // Authority side: NetZoneScope::MayBeToldOf for a connected peer.
    [[nodiscard]] bool MayBeToldOf(PeerId peer, ZoneId zone) const;

    //-------------------------------------------------------------------------
    // Desync probes
    //
    // Dev-only, off unless asked for. See NetDesyncProbe.h for what is folded
    // and why the two rules that shape it are not optional.
    //-------------------------------------------------------------------------

    // Ticks between probes; zero is off.
    void SetDesyncInterval(std::uint32_t ticks) { DesyncInterval = ticks; }
    [[nodiscard]] std::uint32_t DesyncIntervalTicks() const
    {
        return DesyncInterval;
    }

    struct DesyncStats
    {
        std::uint32_t Reports = 0;
        std::size_t BytesQueued = 0;
    };

    // Authority: one report per peer when the cadence has come round. Called
    // after Publish, so what it describes is what the peer was just told.
    DesyncStats PublishDesync(NetSession& session, const ReplicationLayout& layout,
                              std::uint64_t tick);

    // Client: compares an arriving report against this machine's own state.
    [[nodiscard]] NetDesyncResult CheckDesync(
        std::span<const std::byte> payload, const World& world,
        const ReplicationLayout& layout,
        const ReplicationInterpolation* interpolation, PeerId self,
        std::uint64_t* reportedTick = nullptr);

    // Client side: one grant, revoke or account from the authority. Accounts go
    // to `world`'s zone store, which the zone's import reads; what an account
    // verb adds is made at once in a zone already resident. A revoke unbinds
    // everything replication bound in a zone this machine keeps, and destroys
    // what its level did not make there (`prefabs` and `interpolation` as a
    // snapshot's destroys use them), so the next grant fills it afresh.
    void ApplyZoneScope(const NetZoneScopeUpdate& update, RuntimeWorld* world = nullptr,
                        INetPrefabSpawner* prefabs = nullptr, ReplicationInterpolation* interpolation = nullptr);

    // What the authority has told this machine to hold. Granted means it has
    // been asked for and not yet confirmed; acked means the confirmation has
    // gone out and state for it may arrive.
    [[nodiscard]] const NetZoneScope& LocalZones() const { return LocalScope; }

    // Client side: confirms every granted zone this machine has actually
    // finished loading, and says nothing about the rest.
    //
    // Asked of the world rather than answered by whoever started the load,
    // because "attached and finalized" is the world's own fact and the
    // confirmation has to mean exactly that. A zone acked while it is still
    // importing is a room the authority begins filling before there is anywhere
    // to put it.
    //
    struct ZoneAckStats
    {
        std::uint32_t Acks = 0;
        std::size_t BytesQueued = 0;
    };

    // A zone resident before its grant was imported without the account, so
    // the account is applied to it (ApplyZoneAccount) before it is confirmed.
    // Each resident zone outside scope control (SetStreamedZones, which a client
    // sets from the same manifest) is confirmed once while it stays resident.
    ZoneAckStats AcknowledgeResidentZones(NetSession& session, RuntimeWorld& world);

    // Simulation ticks between snapshots. One publishes as fast as the world
    // moves; higher trades freshness for bandwidth, which is the trade that
    // decides how many players fit in a session -- the cost of a snapshot is
    // paid per peer, so halving the rate halves the authority's whole outbound
    // bill. Mirrored motion stays smooth because the interpolation buffer
    // already presents between samples rather than stepping on arrival.
    //
    // Zero and one both mean every tick.
    void SetPublishInterval(std::uint32_t ticks) { PublishInterval = ticks; }
    [[nodiscard]] std::uint32_t PublishIntervalTicks() const
    {
        return PublishInterval;
    }

    // Bytes one snapshot may occupy, clamped to what a datagram can carry.
    // Lowering it does not lose anything: what does not fit is deferred and
    // arrives in a later snapshot, so this trades how quickly a peer converges
    // on the world against how much of the link the authority takes to do it.
    void SetSnapshotBytes(std::size_t bytes);
    [[nodiscard]] std::size_t SnapshotBytes() const { return Budget; }

    // What the last publish that actually went out cost. Held rather than
    // returned only, because the frame that publishes and the panel that reads
    // are different callers, and a publish the cadence skipped has nothing to
    // say -- reporting zeroes for it would read as a session that stopped.
    [[nodiscard]] const PublishStats& LastPublish() const { return Published; }

    // Client side. `payload` is one channel message, still carrying its kind
    // byte. Returns what happened; a payload that is not a snapshot is ignored
    // rather than treated as an error, because other kinds share this channel.
    SnapshotApplyResult Apply(std::span<const std::byte> payload, World& world,
                              const WorldComponentSchema& schema,
                              const ReplicationLayout& layout,
                              INetPrefabSpawner* prefabs = nullptr,
                              ClientPrediction* prediction = nullptr,
                              ReplicationInterpolation* interpolation = nullptr,
                              RuntimeWorld* zones = nullptr);

    // Client side. What the last snapshot this machine applied did to it:
    // spawned, updated, destroyed, components removed, authored entities bound
    // or deferred, recipes it had no builder for. Every one of these was
    // computed and discarded, so "why did that not appear" had no answer short
    // of a debugger.
    [[nodiscard]] const SnapshotApplyResult& LastApply() const { return Applied; }

    // Client side. The newest snapshot tick this machine has applied. Used for
    // the shared clock; what the authority is told about delivery is the ack
    // below, which names snapshots rather than moments.
    [[nodiscard]] std::uint64_t AppliedSnapshot() const { return AppliedTick; }

    // Client side. Which snapshots this machine has actually applied, which is
    // what travels back so the next difference is measured from a state it
    // really reached.
    [[nodiscard]] const NetSnapshotAck& AppliedAck() const { return AppliedAcks; }

    // A peer that left keeps no baseline: it would be a growing memory cost
    // against a peer that will never receive anything again, and a peer id can
    // be reused.
    void ForgetPeer(PeerId peer);
    // Session over. Identity and baselines are session-transient by definition. What a client named in `world`, where
    // there is one, is marked replicated no longer, so that hosting from it does not send it.
    void Reset(World* world);

    [[nodiscard]] std::size_t TrackedPeers() const { return Peers.size(); }
    [[nodiscard]] const ReplicationClientIdentity& ClientEntities() const
    {
        return ClientMap;
    }

    // The authority's half of the same question: which of this machine's
    // entities a wire identity names. Const on purpose -- minting belongs to
    // the publish walk, and an identity handed out for an entity the walk never
    // visits is one nothing would ever release.
    [[nodiscard]] const ReplicationAuthorityIdentity& AuthorityEntities() const
    {
        return Identity;
    }

    // What the machines of the session call `entity`, asked on any of them. None before the publish that first tells of it.
    [[nodiscard]] NetEntityId NameOf(EntityId entity) const;

    // What has been published and when each part of it last moved, and how far
    // through that history one peer has been carried. Together these answer why
    // a field has or has not reached a peer, which was previously answerable
    // only by reading the writer.
    //
    // Const, and const is load-bearing. Both are the publish walk's to write:
    // a floor moved by anything else is a peer credited with state it never
    // proved it holds, which is silent and permanent.
    [[nodiscard]] const ReplicationChangeStore& PublishedState() const
    {
        return Changes;
    }
    // Null for a peer this authority is not serving.
    [[nodiscard]] const ReplicationPeerState* PeerBaseline(PeerId peer) const;

private:
    void ReleaseRevokedZone(RuntimeWorld& world, ZoneId zone, INetPrefabSpawner* prefabs,
                            ReplicationInterpolation* interpolation);
    void UnmarkClientEntities(World& world) const;

    ReplicationAuthorityIdentity Identity;
    ReplicationChangeStore Changes;
    // Those in an episode now, by entity and wire key, and the publish last looked at.
    std::map<std::pair<std::uint64_t, std::uint8_t>, RepeatedFailureLog> NotFiniteLogs;
    std::uint64_t NotFiniteReportedAt = 0;
    // Counts publishes, and is what "since" means in every floor and every
    // change stamp. Its own counter rather than the simulation tick, because it
    // must increase on every pass and a tick need not.
    std::uint64_t Generation = 0;
    std::unordered_map<PeerId, ReplicationPeerState> Peers;
    // A client has one authority, so it has one scope rather than a map.
    NetZoneScope LocalScope;
    // Client side: resident zones outside scope control this machine has confirmed, ascending.
    std::vector<ZoneId> UngatedConfirmed_;
    // Ascending: the writer binary-searches it once per entity per peer.
    std::vector<ZoneId> StreamedZones_;
    // PersistentEntityIndex::Changes at the last account pass, and whether a
    // change could not be sent then.
    std::uint64_t AccountChurn = 0;
    bool AccountsOwed = false;
    // Each accounted zone's ids as last computed, and the index's count then.
    struct CachedAccount
    {
        ZoneId Zone;
        StoragePartitionId Partition;
        ZoneStateScope Scope;
        std::uint64_t Stamp = 0;
        ZoneAccountIds Ids;
    };
    std::vector<CachedAccount> AccountCache_;
    ZoneAccountTotals AccountTotals_;
    // The peers that pass served, since a peer joining is owed every ungated
    // account however quiet the world is.
    std::vector<PeerId> AccountedPeers;
    ReplicationClientIdentity ClientMap;
    SnapshotApplyResult Applied;
    std::uint64_t AppliedTick = 0;
    NetSnapshotAck AppliedAcks;

    // The shipping cadence, not one-per-tick: a cvar's OnChange fires on
    // change, so a default that disagreed with the cvar's would mean the
    // engine ran at a rate nobody chose until someone happened to set it.
    std::uint32_t PublishInterval = kNetDefaultSnapshotInterval;
    std::uint32_t DesyncInterval = 0;
    std::uint64_t LastDesyncTick = 0;
    bool HasProbed = false;
    std::vector<NetDesyncSample> ProbeSamples;
    // The tick a snapshot last went out on, and whether one ever has. Compared
    // as a difference rather than a remainder on purpose: a host running slower
    // than its tick rate advances the tick index by several per frame, and a
    // remainder test on a stride it never lands on would stop publishing for
    // the rest of the session.
    std::uint64_t LastPublishedTick = 0;
    bool HasPublished = false;
    std::size_t Budget = kNetDefaultSnapshotBytes;
    PublishStats Published;
    // Reused across peers and frames. Sized once to the largest datagram a
    // channel will fragment for us, so publishing allocates nothing per frame.
    std::vector<std::byte> Scratch;
};
