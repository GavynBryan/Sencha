#include <net/ReplicationSnapshot.h>

#include <net/ReplicationChangeStore.h>

#include <ecs/Query.h>
#include <ecs/World.h>
#include <ecs/WorldComponentSchema.h>
#include <net/NetReplicationComponents.h>
#include <net/ReplicationInterpolation.h>
#include <world/RuntimeWorld.h>
#include <world/identity/PersistentEntityIndex.h>
#include <world/transform/DerivedTransform.h>

#include <algorithm>
#include <cassert>
#include <cstring>
#include <optional>

namespace
{
    //-------------------------------------------------------------------------
    // A decoded snapshot, before any of it has been applied.
    //
    // A snapshot is read whole and then written whole. The two halves are split
    // because they fail differently: reading is where a peer's bytes can be
    // wrong, and writing is where the world changes, and those must not be the
    // same pass. They were, and a truncation partway through left entities
    // already destroyed, others already created, and a third half-written --
    // with nothing to undo any of it.
    //
    // The created ones were the lasting damage. An entity bound to an identity
    // but never finished is not spawned again on the next snapshot, so it never
    // runs its recipe and never gains a world transform: correct in state,
    // invisible on screen, for the rest of the session.
    //
    // So the read half may fail anywhere, having touched neither the world nor
    // the identity map, and the write half cannot fail at all.
    //-------------------------------------------------------------------------
    enum class SnapshotSink : std::uint8_t
    {
        // Straight onto the entity.
        World,
        // Held for the predictor to argue with what this machine simulated.
        Prediction,
        // Held with the tick it describes, to be presented later: the pose, and the relocation
        // serial and the gravity frame it is sampled under.
        Interpolation,
    };

    struct PlannedComponent
    {
        const ReplicatedComponent* Layout = nullptr;
        SnapshotSink Sink = SnapshotSink::World;
        // Where this component's decoded bytes start in the plan's arena, and
        // how many: its size, or the length of its staged wire image.
        std::size_t Offset = 0;
        std::size_t Size = 0;
        // Whether the entity will already carry the column when this is
        // written: overwrite in place, or add. Decided while reading, which is
        // sound for an entity that already exists, because reading changes
        // nothing that could make it wrong. A spawn decides at the write --
        // there was no entity to ask.
        bool PresentInWorld = false;
        // Which fields the message actually carried. Only consulted where the
        // staged baseline is not the receiver's own value: a prefab spawn,
        // where the fields the wire left alone must keep what the prefab put
        // there rather than the defaults staging started from.
        std::uint64_t FieldMask = 0;
    };

    struct PlannedEntityUpdate
    {
        NetEntityId Id;
        // The entity this lands on, or invalid when the write half has to
        // create one.
        EntityId Local;
        bool Spawned = false;
        std::size_t FirstComponent = 0;
        std::uint32_t ComponentCount = 0;
        // Components the entity no longer carries, as wire keys into the
        // layout. Indices rather than pointers, into the plan's own list.
        std::size_t FirstRemoval = 0;
        std::uint32_t RemovalCount = 0;
        // The wire named an authored entity this machine has not loaded yet.
        // Its bytes are read so the stream stays aligned and then dropped, and
        // the snapshot is reported incomplete so it is never acknowledged --
        // which is what keeps the authority's floor where it was and makes the
        // entity arrive again.
        bool Deferred = false;
        // Bind the identity at commit. True for an authored entity recognised
        // through the index rather than created here.
        bool BindIdentity = false;
        // The prefab this spawn instantiates, read out of the snapshot's own
        // bytes while planning and already proved buildable by then. Invalid
        // for a spawn that names none, which is a bare entity.
        AssetId Prefab;
        // The zone the authority holds it in, when the record named one and
        // this machine places entities by zone. Invalid is the persistent
        // partition.
        bool ZoneNamed = false;
        ZoneId Zone;
    };

    // A count is bounded by the entity cap and checked against it on the way in,
    // so a width that could not address the cap would be a decoder refusing
    // snapshots the writer is allowed to produce.
    static_assert(ReplicationCaps{}.MaxEntitiesPerSnapshot
                      <= (1u << ReplicationSnapshotWire::CountBits),
                  "the count width has to address the cap it is checked against");
    constexpr std::uint8_t kCountBits = ReplicationSnapshotWire::CountBits;
    constexpr std::uint8_t kSequenceBits = ReplicationSnapshotWire::SequenceBits;
    constexpr std::uint8_t kComponentCountBits =
        ReplicationSnapshotWire::ComponentCountBits;
    constexpr std::uint8_t kComponentIndexBits =
        ReplicationSnapshotWire::ComponentIndexBits;
    constexpr std::uint8_t kAuthoredPresentBits =
        ReplicationSnapshotWire::AuthoredPresentBits;
    constexpr std::uint8_t kRemovalsPresentBits =
        ReplicationSnapshotWire::RemovalsPresentBits;
    constexpr std::uint8_t kZonePresentBits = ReplicationSnapshotWire::ZonePresentBits;

    void WriteNetEntityId(NetBitWriter& writer, NetEntityId id)
    {
        writer.WriteVarUInt(id.Value);
    }

    bool ReadNetEntityId(NetBitReader& reader, NetEntityId& out)
    {
        std::uint64_t value = 0;
        if (!reader.ReadVarUInt(value))
            return false;
        out = NetEntityId{ value };
        return true;
    }

    // Not a constant any more: an identity is as wide as it needs to be.
    std::size_t NetEntityIdBits(NetEntityId id)
    {
        return NetVarUIntBits(id.Value);
    }

    // What an entity is drawn with now: the default when it carries none.
    template <typename T>
    T DrawnValueOf(const World& world, EntityId entity)
    {
        const T* drawn = world.TryGetIfRegistered<T>(entity);
        return drawn != nullptr ? *drawn : T{};
    }

    template <typename T>
    std::optional<T> MirroredValue(std::span<const PlannedComponent> planned, std::span<const std::byte> decoded)
    {
        std::optional<T> value;
        for (const PlannedComponent& slot : planned)
        {
            if (slot.Sink != SnapshotSink::Interpolation || slot.Layout->Type != ResolveComponentTypeId<T>())
                continue;
            assert(slot.Size == sizeof(T));
            std::memcpy(&value.emplace(), decoded.data() + slot.Offset, sizeof(T));
        }
        return value;
    }

    // The serial and the gravity frame first, whatever the table's order: the pose was sampled under them.
    void CommitMirrored(ReplicationInterpolation& mirrored, const World& world, EntityId entity, std::uint64_t tick,
                        std::span<const PlannedComponent> planned, std::span<const std::byte> decoded)
    {
        std::optional<LocalTransform> pose = MirroredValue<LocalTransform>(planned, decoded);
        std::optional<RelocationSerial> serial = MirroredValue<RelocationSerial>(planned, decoded);
        std::optional<GravityFrame> frame = MirroredValue<GravityFrame>(planned, decoded);
        // A frame can turn on a body that stays where it is, and only a sample is ever drawn.
        if (frame && !pose)
        {
            const LocalTransform* last = mirrored.TryAuthoritative(entity);
            pose = last != nullptr ? *last : DrawnValueOf<LocalTransform>(world, entity);
        }
        if (pose && !serial && mirrored.TryAuthoritativeSerial(entity) == nullptr)
            serial = DrawnValueOf<RelocationSerial>(world, entity);
        if (pose && !frame && mirrored.TryAuthoritativeGravityFrame(entity) == nullptr)
            frame = DrawnValueOf<GravityFrame>(world, entity);
        if (serial)
            mirrored.CommitSerial(entity, *serial);
        if (frame)
            mirrored.CommitGravityFrame(entity, *frame);
        if (pose)
            mirrored.Commit(entity, tick, *pose);
    }

    // The invalid zone is the persistent partition, which every machine has.
    std::optional<StoragePartitionId> ResidentPartitionOf(const RuntimeWorld& zones, ZoneId zone)
    {
        if (!zone.IsValid())
            return PersistentStoragePartition;
        const RuntimeZoneRecord* record = zones.FindZone(zone);
        if (record == nullptr || record->State != RuntimeZoneLoadState::Resident)
            return std::nullopt;
        return record->Partition;
    }
}

const ReplicationCaps& ReplicationDefaultCaps()
{
    static const ReplicationCaps caps;
    return caps;
}

std::string_view SnapshotApplyErrorToString(SnapshotApplyError error)
{
    switch (error)
    {
    case SnapshotApplyError::None:                   return "none";
    case SnapshotApplyError::Truncated:              return "truncated";
    case SnapshotApplyError::CapExceeded:            return "cap exceeded";
    case SnapshotApplyError::UnknownComponent:       return "unknown component key";
    case SnapshotApplyError::UnknownComponentStorage:
        return "no storage for component";
    case SnapshotApplyError::ComponentAddFailed:     return "could not add component";
    }
    return "unknown";
}

//=============================================================================
// ReplicationPeerState
//=============================================================================

std::uint64_t ReplicationPeerState::Floor(NetEntityId id) const
{
    const auto it = Entities.find(id);
    return it == Entities.end() ? 0 : it->second.Floor;
}

bool ReplicationPeerState::Knows(NetEntityId id) const
{
    // Proof, not a record of having tried. A generation is one-based, so a
    // non-zero floor is exactly "this peer has confirmed something about it".
    return Floor(id) != 0;
}

std::uint32_t ReplicationPeerState::LastSentAt(NetEntityId id) const
{
    const auto it = Entities.find(id);
    return it == Entities.end() ? 0 : it->second.LastSentAt;
}

void ReplicationPeerState::BeginSnapshot(std::uint32_t sequence)
{
    NextSequence = std::max(NextSequence, sequence + 1);
    if (First == 0)
        First = sequence;

    // The oldest one goes rather than the floors it was waiting to raise. It is
    // dropped exactly as an expired one is: what it carried simply stays owed,
    // and the next snapshot that has room describes it again. Clearing the
    // floors instead would throw away every entity this peer has genuinely
    // confirmed, which under a byte budget is worse than the silence it is
    // reacting to -- the seeding it forces competes for room with the state
    // that actually moved.
    if (Pending.size() >= kMaxUnacknowledged)
        Pending.erase(Pending.begin());

    if (Pending.empty() || Pending.back().Sequence != sequence)
    {
        Pending.push_back(
            SentSnapshot{ .Sequence = sequence, .Entities = {}, .Destroyed = {} });
    }
}

void ReplicationPeerState::RecordSent(std::uint32_t sequence, NetEntityId id,
                                      std::uint64_t generation)
{
    // Held aside, not applied. How far a peer has been carried only changes
    // when the peer says so, because a snapshot that was written is not a
    // snapshot that arrived.
    if (Pending.empty() || Pending.back().Sequence != sequence)
        BeginSnapshot(sequence);

    Pending.back().Entities.emplace_back(id, generation);
    // Whose turn it was, which is settled by the writing and not by the
    // arriving: an entity resent every snapshot to a peer whose acknowledgements
    // are lost is being served, not starved.
    EntityRecord& record = Entities[id];
    record.LastSentAt = std::max(record.LastSentAt, sequence);
}

void ReplicationPeerState::NoteDeparted(NetEntityId id)
{
    // Only a peer that has been told about it can be owed the news -- but told
    // means written to, not confirmed. A spawn whose acknowledgement was lost
    // may still have arrived, so the client may be holding the entity; a destroy
    // for one it never had is discarded on arrival, and a destroy withheld from
    // one that did leaves it there forever.
    const bool tracked = Entities.erase(id) != 0;
    if (!tracked)
        return;
    if (std::find(Departed.begin(), Departed.end(), id) == Departed.end())
        Departed.push_back(id);
    for (SentSnapshot& snapshot : Pending)
        std::erase_if(snapshot.Entities, [id](const auto& entry) { return entry.first == id; });
}

void ReplicationPeerState::NoteSeeded(NetEntityId id)
{
    std::erase(Departed, id);
    for (SentSnapshot& snapshot : Pending)
        std::erase(snapshot.Destroyed, id);
}

void ReplicationPeerState::RecordDestroysSent(std::uint32_t sequence,
                                              std::span<const NetEntityId> ids)
{
    if (ids.empty())
        return;
    if (Pending.empty() || Pending.back().Sequence != sequence)
        BeginSnapshot(sequence);
    Pending.back().Destroyed.assign(ids.begin(), ids.end());
}

void ReplicationPeerState::Acknowledge(const NetSnapshotAck& ack)
{
    if (!ack.Any())
        return;

    std::size_t settled = 0;
    for (const SentSnapshot& snapshot : Pending)
    {
        if (ack.Confirms(snapshot.Sequence))
        {
            for (const auto& [id, generation] : snapshot.Entities)
            {
                EntityRecord& record = Entities[id];
                record.Floor = std::max(record.Floor, generation);
            }
            // Heard and understood: the debt is settled.
            for (NetEntityId id : snapshot.Destroyed)
                std::erase(Departed, id);
        }
        else if (snapshot.Sequence > ack.Newest())
        {
            // Still in flight. Everything behind it is too, because sequences
            // leave in order.
            break;
        }
        // Otherwise: sent, never confirmed, and no proof can still arrive. It
        // is dropped without raising anything -- what it carried stays owed,
        // and the next snapshot describes it again.
        ++settled;
    }

    Pending.erase(Pending.begin(),
                  Pending.begin() + static_cast<std::ptrdiff_t>(settled));
}

void ReplicationPeerState::Forget(NetEntityId id)
{
    Entities.erase(id);
    std::erase(Departed, id);
    for (SentSnapshot& snapshot : Pending)
    {
        std::erase_if(snapshot.Entities, [id](const auto& entry) {
            return entry.first == id;
        });
        std::erase(snapshot.Destroyed, id);
    }
}

void ReplicationPeerState::Clear()
{
    Entities.clear();
    Departed.clear();
    Pending.clear();
    First = 0;
    Scope.Clear();
}

//=============================================================================
// Identity
//=============================================================================

NetEntityId ReplicationAuthorityIdentity::IdFor(EntityId entity)
{
    const auto it = Forward.find(entity);
    if (it != Forward.end())
        return it->second;

    const NetEntityId minted{ NextId++ };
    Forward.emplace(entity, minted);
    Reverse.emplace(minted, entity);
    return minted;
}

EntityId ReplicationAuthorityIdentity::TryResolve(NetEntityId id) const
{
    const auto it = Reverse.find(id);
    return it == Reverse.end() ? EntityId{} : it->second;
}

NetEntityId ReplicationAuthorityIdentity::TryFind(EntityId entity) const
{
    const auto it = Forward.find(entity);
    return it == Forward.end() ? NetEntityId{} : it->second;
}

void ReplicationAuthorityIdentity::Release(EntityId entity)
{
    const auto it = Forward.find(entity);
    if (it == Forward.end())
        return;
    Reverse.erase(it->second);
    Forward.erase(it);
}

void ReplicationAuthorityIdentity::ForgetDead(const World& world)
{
    std::erase_if(Forward, [&](const auto& entry) {
        if (world.IsAlive(entry.first))
            return false;
        Reverse.erase(entry.second);
        return true;
    });
}

std::uint64_t ReplicationWireContext::WireEntity(EntityId entity) const
{
    if (!entity.IsValid())
        return 0;
    if (Client != nullptr)
        return Client->TryFind(entity).Value;
    if (Authority == nullptr)
        return 0;
    if (const NetEntityId known = Authority->TryFind(entity); known.IsValid())
        return known.Value;
    // Minted only for what replication would mint anyway: a live entity
    // marked for it. Anything else means nothing on another machine.
    if (Entities == nullptr || !Entities->IsAlive(entity) || !Entities->IsRegistered<NetReplicated>()
        || !Entities->HasComponent<NetReplicated>(entity))
        return 0;
    return Authority->IdFor(entity).Value;
}

EntityId ReplicationWireContext::LocalEntity(std::uint64_t wire) const
{
    if (wire == 0)
        return {};
    const NetEntityId id{ wire };
    const EntityId entity = Client != nullptr      ? Client->TryResolve(id)
                          : Authority != nullptr ? Authority->TryResolve(id)
                                                 : EntityId{};
    if (!entity.IsValid() && Client != nullptr && Unresolved != nullptr)
        Unresolved->push_back(wire);
    return entity.IsValid() && Entities != nullptr && Entities->IsAlive(entity) ? entity : EntityId{};
}

EntityId ReplicationClientIdentity::TryResolve(NetEntityId id) const
{
    const auto it = Entries.find(id);
    return it == Entries.end() ? EntityId{} : it->second;
}

NetEntityId ReplicationClientIdentity::TryFind(EntityId entity) const
{
    const auto it = Names.find(entity);
    return it == Names.end() ? NetEntityId{} : it->second;
}

void ReplicationClientIdentity::Bind(NetEntityId id, EntityId entity, bool authored)
{
    // Rebinding an identity onto a different entity -- which is what
    // recognising an authored copy does -- drops the old pairing from both
    // directions, so nothing goes on answering to a name it has lost.
    const auto existing = Entries.find(id);
    if (existing != Entries.end())
        Names.erase(existing->second);

    Entries[id] = entity;
    Names[entity] = id;
    if (authored)
        AuthoredBindings.insert(id);
    else
        AuthoredBindings.erase(id);
}

void ReplicationClientIdentity::Unbind(NetEntityId id)
{
    const auto it = Entries.find(id);
    if (it == Entries.end())
        return;
    Names.erase(it->second);
    Entries.erase(it);
    AuthoredBindings.erase(id);
}

bool ReplicationReleaseClientEntity(ReplicationClientIdentity& identity, NetEntityId id, World& world,
                                    INetPrefabSpawner* prefabs, ReplicationInterpolation* interpolation,
                                    bool destroy)
{
    const EntityId entity = identity.TryResolve(id);
    identity.Unbind(id);
    identity.Deferred().ForgetEntity(entity);
    // Poses held for an entity that is gone, or that stops answering to the wire, describe nothing.
    if (interpolation != nullptr && entity.IsValid())
        interpolation->Forget(entity);
    if (!destroy || !entity.IsValid() || !world.IsAlive(entity))
        return false;
    // A prefab body is a group, and the wire only ever names its root.
    if (prefabs != nullptr)
        prefabs->Despawn(world, entity);
    else
        world.DestroyEntity(entity);
    return true;
}

//=============================================================================
// Writing
//=============================================================================

namespace
{
    // The fixed part of every snapshot: the tick, this snapshot's name, the
    // command acknowledgement, and the two counts.
    constexpr std::size_t kHeaderBits = ReplicationSnapshotWire::TickBits
                                      + kSequenceBits
                                      + ReplicationSnapshotWire::CommandAckBits
                                      + kCountBits + kCountBits;

    struct MentionedComponent
    {
        std::uint32_t Component = 0;
        std::uint64_t Fields = 0;
        std::size_t FirstElement = 0;
        std::size_t ElementCount = 0;
    };

    // What a snapshot would say about one entity for one peer, and what saying
    // it would cost. Decided before anything is written, because a bit writer
    // cannot be rewound: an entity discovered not to fit half way through its
    // own encoding cannot be taken back out.
    struct PlannedEntity
    {
        const ReplicationChangeStore::EntityState* Entity = nullptr;
        // Which snapshot last carried it to this peer. Zero has never been sent,
        // and sorts first for that reason.
        std::uint32_t LastSentAt = 0;
        std::size_t Bits = 0;
        // The components this record names and their owed field masks. Held
        // rather than recomputed at write time so the bytes written are
        // necessarily the bytes measured.
        std::size_t FirstMention = 0;
        std::uint32_t MentionCount = 0;
        // Whether this record carries the entity's authored identity.
        bool SendAuthored = false;
        bool SendZone = false;
        // How many of the entity's recorded removals this peer has not been
        // told about. They are the leading ones: a removal is recorded with the
        // generation it happened at, and the list is only ever appended to.
        std::uint32_t OwedRemovals = 0;
        // This peer has confirmed nothing about it, so what it costs is the
        // whole entity rather than what moved. The expensive half of a join,
        // and the half that is supposed to stop.
        bool Seeding = false;
        // Driven by the peer this snapshot is for. Everything else this peer
        // receives is mirrored and presented a fixed distance in the past, so a
        // late sample is smoothed over; its own entity is what its prediction
        // argues with, and a late one means it keeps predicting uncorrected
        // until the correction is large enough to see as a jump.
        bool Owned = false;
    };

    // Plans one entity, appending its masks. Returns false when this peer is
    // owed nothing about it: absence means "unchanged" on the far side, so
    // saying nothing is the whole message, and an entity that appeared with
    // every mask clear would cost its envelope to say it.
    bool PlanEntity(const ReplicationChangeStore::EntityState& entity,
                    const ReplicationLayout& layout,
                    const ReplicationPeerState& peer, std::uint32_t ownerPeer,
                    std::vector<MentionedComponent>& mentions, std::vector<std::uint64_t>& elements,
                    PlannedEntity& out)
    {
        const std::uint64_t floor = peer.Floor(entity.Id);
        const bool isOwner = ownerPeer != 0 && entity.Owner == ownerPeer;
        const bool seesOwnerFields =
            isOwner || (ownerPeer != 0 && entity.Anchored && entity.RelevantPeer == ownerPeer);
        // A transfer makes owner-gated runs newly visible to one peer and newly
        // hidden from another without any of them having changed value, so the
        // fields' own history cannot express it.
        const bool ownershipMoved = entity.OwnerChangedAt > floor;

        const std::size_t first = mentions.size();
        const std::size_t firstElement = elements.size();
        // One bit for whether anything was removed, and the count only when
        // something was. A component leaving is rare and an entity is common,
        // so a byte-wide count on every entity of every snapshot costs more
        // over a seeding datagram than the removals it describes ever will.
        std::size_t bits = NetEntityIdBits(entity.Id) + kComponentCountBits
                         + kRemovalsPresentBits;

        // Whether the authored identity rides with this record. Sent while the
        // peer has confirmed nothing about the entity, which is exactly while
        // it might still have to recognise its own copy rather than build one.
        // The bit itself is unconditional: a reader cannot infer what a writer
        // knew about its floor, and a bit the two disagree about is the rest of
        // the snapshot read at the wrong offset.
        const bool sendAuthored = IsAuthoredPersistentEntityId(entity.Persistent) && !peer.Knows(entity.Id);
        bits += kAuthoredPresentBits;
        if (sendAuthored)
            bits += NetVarUIntBits(entity.Persistent.Value);

        const bool sendZone = entity.ZoneChangedAt > floor;
        bits += kZonePresentBits;
        if (sendZone)
            bits += NetVarUIntBits(entity.Zone.Value);

        bool owedAnything = sendZone;

        // A component this peer was shown and has not been told is gone. Owed
        // to a peer whose floor predates the removal, which is also every peer
        // that has never heard of the entity -- harmless, because a client
        // removing a component it does not have is already true.
        std::uint32_t owedRemovals = 0;
        for (const ReplicationChangeStore::RemovedComponent& gone : entity.Removed)
        {
            if (gone.RemovedAt <= floor)
                continue;
            ++owedRemovals;
            bits += kComponentIndexBits;
        }
        if (owedRemovals != 0)
            bits += kComponentCountBits;
        owedAnything = owedAnything || owedRemovals != 0;

        for (std::size_t i = 0; i < entity.Components.size(); ++i)
        {
            const ReplicationChangeStore::ComponentState& held = entity.Components[i];
            const ReplicatedComponent* component = layout.At(held.WireIndex);
            // The store only ever records components the layout has, so a
            // missing one means the two disagree about the table they were built
            // from, and the index about to be written names nothing.
            assert(component != nullptr && "store holds a component the layout lost");

            const std::size_t elementStart = elements.size();
            const std::uint64_t owed =
                ReplicationOwedFields(*component, held, floor, ownershipMoved, seesOwnerFields, &elements);
            const bool announced = held.AddedAt <= floor;
            const bool seedsOwnersPrediction = isOwner && component->Predicted;
            if (owed == 0 && announced && !seedsOwnersPrediction)
                continue;
            const std::span<const std::uint64_t> carried =
                std::span<const std::uint64_t>(elements).subspan(elementStart);
            mentions.push_back(MentionedComponent{ .Component = static_cast<std::uint32_t>(i),
                                                   .Fields = owed,
                                                   .FirstElement = elementStart,
                                                   .ElementCount = carried.size() });
            owedAnything = owedAnything || owed != 0 || !announced;
            bits += kComponentIndexBits
                  + ReplicationEncodedComponentBits(*component, held.Bytes, owed, carried);
        }

        // An entity this peer has confirmed nothing about still needs announcing
        // even when every field sits where it was: the announcement is what makes
        // the client create it at all, and an entity whose replicated state is
        // all defaults is exactly the case where no field has moved.
        if (!owedAnything && peer.Knows(entity.Id))
        {
            mentions.resize(first);
            elements.resize(firstElement);
            return false;
        }

        out = PlannedEntity{
            .Entity = &entity,
            .LastSentAt = peer.LastSentAt(entity.Id),
            .Bits = bits,
            .FirstMention = first,
            .MentionCount = static_cast<std::uint32_t>(mentions.size() - first),
            .SendAuthored = sendAuthored,
            .SendZone = sendZone,
            .OwedRemovals = owedRemovals,
            .Seeding = !peer.Knows(entity.Id),
            .Owned = isOwner,
        };
        return true;
    }

    // Records a snapshot always has room for, however much the peer's own
    // entities want. Destroys are the one record nothing later repeats, so a
    // budget that could be taken entirely by updates would leave a client
    // holding an entity that is never mentioned again.
    constexpr std::size_t kGuaranteedDestroys = 4;

    // The most destroys one snapshot carries. Paced rather than dropped -- the
    // debt is owed until the peer confirms it -- because a sweep that emptied a
    // zone would otherwise spend a whole datagram on the news while the player's
    // own entity waited behind it.
    constexpr std::size_t kMaxDestroysPerSnapshot = 32;

    // Keeps the costliest few, largest first, ties by identity so the list is
    // the same for two runs of one simulation. A fixed four-slot shift rather
    // than a sort: this runs once per entity actually written, and the whole
    // point of a bounded answer is that finding it costs nothing worth
    // measuring.
    void NoteCost(std::array<SnapshotWriteResult::EntityCost,
                             SnapshotWriteResult::kCostliestTracked>& top,
                  NetEntityId id, std::size_t bits)
    {
        const auto beats = [&](const SnapshotWriteResult::EntityCost& held) {
            return bits > held.Bits
                || (bits == held.Bits && (held.Id.Value == 0
                                          || id.Value < held.Id.Value));
        };

        std::size_t at = top.size();
        while (at > 0 && beats(top[at - 1]))
            --at;
        if (at == top.size())
            return;

        for (std::size_t i = top.size() - 1; i > at; --i)
            top[i] = top[i - 1];
        top[at] = SnapshotWriteResult::EntityCost{ id, bits };
    }
}

SnapshotWriteResult ReplicationWriteSnapshot(const SnapshotWriteRequest& request,
                                             std::span<std::byte> out)
{
    SnapshotWriteResult result;
    if (request.Layout == nullptr || request.Peer == nullptr
        || request.Changes == nullptr)
    {
        return result;
    }

    // Zero is the acknowledgement's "nothing yet", so a snapshot written under
    // it can never be confirmed: every delta would be measured from first
    // contact forever, which reads as bandwidth rather than as a defect.
    assert(request.Sequence != 0
           && "A snapshot needs a sequence; take it from the peer state.");

    const ReplicationLayout& layout = *request.Layout;
    const ReplicationChangeStore& changes = *request.Changes;
    ReplicationPeerState& peer = *request.Peer;
    const std::uint64_t generation = changes.Generation();

    // Before any difference is computed, so the whole snapshot is measured from
    // one set of floors rather than from ones that moved part way through.
    peer.BeginSnapshot(request.Sequence);

    // Anything this peer was told about and the world no longer has. Kept per
    // peer rather than read straight off the store, because a peer that was
    // never told about an entity has nothing to forget, and one whose destroy
    // was lost still needs telling.
    for (NetEntityId id : changes.Departed())
        peer.NoteDeparted(id);

    // Whether an entity's zone is one this peer may currently be told about:
    // granted and acked under scope control, confirmed otherwise. See
    // SnapshotWriteRequest::StreamedZones.
    const std::span<const ZoneId> streamed = request.StreamedZones;
    const auto withheld = [&](ZoneId zone) {
        if (!zone.IsValid())
            return false;
        const bool controlled = std::binary_search(
            streamed.begin(), streamed.end(), zone,
            [](ZoneId a, ZoneId b) { return a.Value < b.Value; });
        return controlled ? !peer.Zones().CanReceive(zone) : !peer.Zones().HasConfirmedUngated(zone);
    };

    // And anything it holds that it may no longer be told about. One the peer
    // was told stands in a zone it no longer holds is forgotten, not destroyed:
    // the client holds it in that zone's partition, so unloading the zone takes
    // it, and a client that keeps the zone keeps what its import made, which
    // the zone's next grant binds again. Anything else -- moved into a zone the
    // peer lacks, or out of relevance -- is destroyed for the peer, since a
    // client keeps what it stops hearing about. NoteDeparted owes a destroy only
    // for an entity written to the peer.
    const auto irrelevant = [&](const ReplicationChangeStore::EntityState& entity) {
        return entity.Anchored
            && (entity.RelevantPeer == kNetAuthorityPeer || entity.RelevantPeer != request.OwnerPeer);
    };
    for (const ReplicationChangeStore::EntityState& entity : changes.Live())
    {
        if (irrelevant(entity))
            peer.NoteDeparted(entity.Id);
        else if (!withheld(entity.Zone))
            continue;
        else if (entity.ZoneChangedAt > peer.Floor(entity.Id))
            peer.NoteDeparted(entity.Id);
        else if (peer.All().contains(entity.Id))
            peer.Forget(entity.Id);
    }

    const std::span<const NetEntityId> owedDestroys = peer.OwedDestroys();

    // What this peer is owed about each entity, and what saying it would cost.
    std::vector<MentionedComponent> mentions;
    mentions.reserve(changes.Size() * 2);
    std::vector<std::uint64_t> elements;
    std::vector<PlannedEntity> planned;
    planned.reserve(changes.Size());
    for (const ReplicationChangeStore::EntityState& entity : changes.Live())
    {
        // The flow-control invariant, in the one place that decides what a peer
        // is owed: nothing is ever said about a room the peer has not confirmed
        // it holds. Not a budget decision and not a deferral -- there is nowhere
        // on that machine to put it, so there is nothing to defer.
        if (withheld(entity.Zone) || irrelevant(entity))
            continue;

        PlannedEntity plan;
        if (PlanEntity(entity, layout, peer, request.OwnerPeer, mentions, elements, plan))
            planned.push_back(plan);
    }

    // Whose turn it is. The peer's own entities first, then longest since it
    // last heard about them -- which puts everything it has never been sent at
    // the front of the rest, and that is the case that matters, because a peer
    // joining a world larger than one datagram is owed all of it at once and can
    // only be seeded a datagram at a time. Identity breaks ties so two runs of
    // the same simulation fill the same way.
    std::sort(planned.begin(), planned.end(),
              [](const PlannedEntity& a, const PlannedEntity& b) {
                  if (a.Owned != b.Owned)
                      return a.Owned;
                  if (a.LastSentAt != b.LastSentAt)
                      return a.LastSentAt < b.LastSentAt;
                  return a.Entity->Id.Value < b.Entity->Id.Value;
              });

    const std::size_t capacityBits = out.size() * 8;
    if (capacityBits < kHeaderBits)
        return result;  // Smaller than an empty snapshot; nothing can be said.
    const std::size_t bodyBits = capacityBits - kHeaderBits;

    // Room set aside for the peer's own entities before destroys take theirs, so
    // that emptying a zone cannot cost a player the correction their prediction
    // is waiting on. Capped so destroys keep a few records of their own: whoever
    // is served first must not be served exclusively.
    std::size_t ownedBits = 0;
    for (const PlannedEntity& plan : planned)
    {
        if (!plan.Owned)
            break;  // Sorted ahead of everything else.
        if (ownedBits + plan.Bits > bodyBits)
            break;
        ownedBits += plan.Bits;
    }
    // What the destroys that are guaranteed room actually cost, so the
    // reservation above cannot claim the space they are promised.
    std::size_t guaranteed = 0;
    for (std::size_t i = 0;
         i < owedDestroys.size() && i < kGuaranteedDestroys; ++i)
    {
        guaranteed += NetEntityIdBits(owedDestroys[i]);
    }
    guaranteed = std::min(bodyBits, guaranteed);
    const std::size_t reserved = std::min(ownedBits, bodyBits - guaranteed);

    // Destroys go in ahead of everything the reservation did not claim. An
    // update that waits is superseded by the next one, so waiting costs it
    // freshness; a destroy that waits leaves a client holding an entity that is
    // not there, which nothing later corrects except the destroy itself. Oldest
    // first, so the tail of a large sweep does not sit behind whatever died
    // since.
    std::size_t destroysWritten = 0;
    std::size_t destroyBits = 0;
    while (destroysWritten < owedDestroys.size()
           && destroysWritten < kMaxDestroysPerSnapshot)
    {
        const std::size_t cost = NetEntityIdBits(owedDestroys[destroysWritten]);
        if (destroyBits + cost > bodyBits - reserved)
            break;
        destroyBits += cost;
        ++destroysWritten;
    }
    const std::span<const NetEntityId> destroyed =
        owedDestroys.subspan(0, destroysWritten);
    result.DestroysDeferred =
        static_cast<std::uint32_t>(owedDestroys.size() - destroysWritten);

    std::size_t used = kHeaderBits + destroyBits;

    // What fits, in that order. An entity is taken whole or not at all: a first
    // send carries the entity's every field, and the client turns that into a
    // spawn, so half of one is not a smaller spawn but a wrong one.
    const std::size_t entityCap = ReplicationDefaultCaps().MaxEntitiesPerSnapshot;
    std::vector<const PlannedEntity*> sending;
    sending.reserve(std::min(planned.size(), entityCap));
    for (const PlannedEntity& plan : planned)
    {
        // Larger than an empty snapshot, so no amount of waiting will find it
        // room. Skipped rather than allowed to block everything behind it, and
        // counted, because an entity that can never be described is a fault
        // somebody has to be told about rather than back-pressure.
        if (kHeaderBits + plan.Bits > capacityBits)
        {
            ++result.EntitiesUnsendable;
            continue;
        }
        if (sending.size() >= entityCap || used + plan.Bits > capacityBits)
        {
            // Deferred, not dropped: nothing about it is recorded as sent, so it
            // stays owed and keeps its place at the front of the next snapshot.
            ++result.EntitiesDeferred;
            // One it has never been sent has been waiting since this peer's
            // first snapshot, not since sequence zero -- a peer that joined a
            // moment ago is not decades behind.
            const std::uint32_t since = plan.LastSentAt != 0
                                            ? plan.LastSentAt
                                            : peer.FirstSequence();
            if (request.Sequence > since)
            {
                result.OldestDeferredSnapshots = std::max(
                    result.OldestDeferredSnapshots, request.Sequence - since);
            }
            continue;
        }
        used += plan.Bits;
        sending.push_back(&plan);
        (plan.Seeding ? result.SeedingBits : result.DeltaBits) += plan.Bits;
        NoteCost(result.Costliest, plan.Entity->Id, plan.Bits);
    }

    NetBitWriter writer(out);
    writer.WriteU64(request.Tick);
    writer.WriteBits(request.Sequence, kSequenceBits);
    writer.WriteU64(request.CommandAck);
    writer.WriteBits(static_cast<std::uint32_t>(destroyed.size()), kCountBits);
    writer.WriteBits(static_cast<std::uint32_t>(sending.size()), kCountBits);

    for (NetEntityId id : destroyed)
        WriteNetEntityId(writer, id);

    for (const PlannedEntity* plan : sending)
    {
        const ReplicationChangeStore::EntityState& entity = *plan->Entity;

        WriteNetEntityId(writer, entity.Id);
        writer.WriteBool(plan->SendAuthored);
        if (plan->SendAuthored)
            writer.WriteVarUInt(entity.Persistent.Value);
        writer.WriteBool(plan->SendZone);
        if (plan->SendZone)
            writer.WriteVarUInt(entity.Zone.Value);
        writer.WriteBits(plan->MentionCount, kComponentCountBits);

        for (std::uint32_t m = 0; m < plan->MentionCount; ++m)
        {
            const MentionedComponent& mention = mentions[plan->FirstMention + m];
            const ReplicationChangeStore::ComponentState& held = entity.Components[mention.Component];
            const ReplicatedComponent* component = layout.At(held.WireIndex);
            writer.WriteBits(held.WireIndex, kComponentIndexBits);

            if (!ReplicationEncodeComponent(
                    *component, held.Bytes, mention.Fields, writer,
                    std::span<const std::uint64_t>(elements).subspan(mention.FirstElement, mention.ElementCount)))
                return result;
        }

        // Then what the entity stopped carrying. After the components rather
        // than before them, so a component removed and added back inside one
        // peer's floor arrives as an add: the wire says what the entity has,
        // and then what it does not.
        writer.WriteBool(plan->OwedRemovals != 0);
        if (plan->OwedRemovals != 0)
        {
            writer.WriteBits(plan->OwedRemovals, kComponentCountBits);
            const std::uint64_t floor = peer.Floor(entity.Id);
            for (const ReplicationChangeStore::RemovedComponent& gone : entity.Removed)
            {
                if (gone.RemovedAt <= floor)
                    continue;
                writer.WriteBits(gone.WireIndex, kComponentIndexBits);
            }
        }
    }

    // The fill arithmetic and the encoder have to agree exactly, or a snapshot
    // that was measured to fit overflows and the whole peer goes unserved. They
    // are separate code reading the same layout, which is precisely the shape
    // that drifts silently.
    assert(writer.BitsWritten() == used
           && "snapshot cost was measured differently than it was written");
    if (writer.Overflowed())
        return result;

    // Recorded only now the whole snapshot has encoded: a record written as each
    // entity went in would, on a snapshot abandoned part way, claim a peer was
    // sent state that never left the building.
    peer.RecordDestroysSent(request.Sequence, destroyed);
    for (const PlannedEntity* plan : sending)
    {
        peer.RecordSent(request.Sequence, plan->Entity->Id, generation);
        if (plan->Seeding)
            peer.NoteSeeded(plan->Entity->Id);
    }

    result.Ok = true;
    result.BytesWritten = writer.BytesWritten();
    result.EntitiesWritten = static_cast<std::uint32_t>(sending.size());
    result.EntitiesDestroyed = static_cast<std::uint32_t>(destroyed.size());
    return result;
}

//=============================================================================
// Applying
//=============================================================================

SnapshotApplyResult ReplicationApplySnapshot(const SnapshotApplyRequest& request,
                                             std::span<const std::byte> bytes)
{
    SnapshotApplyResult result;
    if (request.Target == nullptr || request.Schema == nullptr
        || request.Layout == nullptr || request.Identity == nullptr)
    {
        result.Error = SnapshotApplyError::Truncated;
        return result;
    }

    World& world = *request.Target;
    const WorldComponentSchema& schema = *request.Schema;
    const ReplicationLayout& layout = *request.Layout;
    ReplicationClientIdentity& identity = *request.Identity;
    const ReplicationCaps& caps = ReplicationDefaultCaps();

    NetBitReader reader(bytes);

    std::uint32_t destroyedCount = 0;
    std::uint32_t updatedCount = 0;
    if (!reader.ReadU64(result.Tick)
        || !reader.ReadBits(kSequenceBits, result.Sequence)
        || !reader.ReadU64(result.CommandAck)
        || !reader.ReadBits(kCountBits, destroyedCount)
        || !reader.ReadBits(kCountBits, updatedCount))
    {
        result.Error = SnapshotApplyError::Truncated;
        return result;
    }

    // Checked before either count is used to loop, so a peer cannot make this
    // spin by claiming four billion entities.
    if (destroyedCount > caps.MaxEntitiesPerSnapshot
        || updatedCount > caps.MaxEntitiesPerSnapshot)
    {
        result.Error = SnapshotApplyError::CapExceeded;
        return result;
    }

    //-------------------------------------------------------------------------
    // Read. Nothing below here touches the world or the identity map.
    //-------------------------------------------------------------------------
    std::vector<NetEntityId> destroyed;
    destroyed.reserve(destroyedCount);
    for (std::uint32_t i = 0; i < destroyedCount; ++i)
    {
        NetEntityId id;
        if (!ReadNetEntityId(reader, id))
        {
            result.Error = SnapshotApplyError::Truncated;
            return result;
        }
        destroyed.push_back(id);
    }

    // Sorted so an update can ask whether its identity is one this same
    // snapshot releases, without a scan per entity. The writer never names an
    // entity in both lists; a peer that does would otherwise have its update
    // resolve to an entity the destroy pass is about to remove, and the write
    // half would land on a dead handle.
    std::vector<NetEntityId> releasing = destroyed;
    std::sort(releasing.begin(), releasing.end(),
              [](NetEntityId a, NetEntityId b) { return a.Value < b.Value; });
    const auto isReleasing = [&releasing](NetEntityId id) {
        return std::binary_search(
            releasing.begin(), releasing.end(), id,
            [](NetEntityId a, NetEntityId b) { return a.Value < b.Value; });
    };

    std::vector<PlannedEntityUpdate> planned;
    std::vector<PlannedComponent> plannedComponents;
    std::vector<const ReplicatedComponent*> plannedRemovals;
    // One arena for every component's decoded bytes, so the write half reads
    // from a single allocation rather than one per component.
    std::vector<std::byte> decoded;
    // A codec component's local value, staged to translate to or from its image.
    std::vector<std::byte> codecLocal;
    std::optional<ReplicationImage> staging;
    planned.reserve(updatedCount);

    for (std::uint32_t i = 0; i < updatedCount; ++i)
    {
        // Field order is the wire contract: identity, then the authored key,
        // then the zone, then the component count. Read in the order the
        // writer writes them.
        NetEntityId id;
        bool hasAuthored = false;
        std::uint64_t authored = 0;
        bool hasZone = false;
        std::uint64_t zone = 0;
        std::uint32_t componentCount = 0;
        if (!ReadNetEntityId(reader, id)
            || !reader.ReadBool(hasAuthored)
            || (hasAuthored && !reader.ReadVarUInt(authored))
            || !reader.ReadBool(hasZone)
            || (hasZone && !reader.ReadVarUInt(zone))
            || !reader.ReadBits(kComponentCountBits, componentCount))
        {
            result.Error = SnapshotApplyError::Truncated;
            return result;
        }
        if (componentCount > caps.MaxComponentsPerEntity)
        {
            result.Error = SnapshotApplyError::CapExceeded;
            return result;
        }

        PlannedEntityUpdate update;
        update.Id = id;
        update.ZoneNamed = hasZone && request.Zones != nullptr;
        update.Zone = ZoneId{ zone };
        update.Local = identity.TryResolve(id);
        update.Spawned = isReleasing(id) || !update.Local.IsValid()
                      || !world.IsAlive(update.Local);
        if (update.Spawned)
            update.Local = EntityId{};

        // An authored entity is already here under its own identity, because
        // this machine loaded the same level. Recognising it is the difference
        // between a door and two doors.
        if (update.Spawned && hasAuthored)
        {
            const PersistentEntityIndex* index =
                world.TryGetResource<PersistentEntityIndex>();
            const EntityId existing =
                index == nullptr ? EntityId{}
                                 : index->TryResolve(PersistentEntityId{ authored });
            if (existing.IsValid() && world.IsAlive(existing))
            {
                update.Local = existing;
                update.Spawned = false;
                update.BindIdentity = true;
                ++result.AuthoredBound;
            }
            else
            {
                // The level has not finished loading, or this build does not
                // have the entity. Creating one would be the duplicate this
                // exists to avoid, so the record is read and dropped.
                update.Deferred = true;
                ++result.AuthoredDeferred;
            }
        }
        update.FirstComponent = plannedComponents.size();
        update.ComponentCount = componentCount;

        const EntityId entity = update.Local;
        const bool spawned = update.Spawned;

        for (std::uint32_t c = 0; c < componentCount; ++c)
        {
            std::uint32_t wireIndex = 0;
            if (!reader.ReadBits(kComponentIndexBits, wireIndex))
            {
                result.Error = SnapshotApplyError::Truncated;
                return result;
            }

            const ReplicatedComponent* component =
                layout.At(static_cast<std::uint8_t>(wireIndex));
            if (component == nullptr)
            {
                result.Error = SnapshotApplyError::UnknownComponent;
                return result;
            }
            if (!world.IsRegistered(component->Type))
            {
                result.Error = SnapshotApplyError::UnknownComponentStorage;
                return result;
            }

            // Decoded into staging first. A delta leaves unmasked fields
            // alone, so staging has to start as whatever those fields should
            // keep: what the entity already holds, or -- on an entity meeting
            // this component for the first time -- the type's own defaults.
            //
            // Not zeroes. A field the wire never carries is a field the sender
            // is saying nothing about, either because it is local to each
            // machine or because it belongs to the owner; zeroing it substitutes
            // a value the type never declared. A pitch limit of zero is a
            // player who cannot look up, on a component that decoded perfectly.
            // A predicted entity's position never reaches the world through
            // here. It is decoded onto the authority's own view of it, which is
            // what the delta is against, and handed to the predictor to argue
            // with what this machine simulated.
            // Which of this entity's already-planned components this one
            // repeats, if any. The writer never names a component twice for one
            // entity; a peer that does gets what it would have got when applies
            // were immediate -- the second decoded against the first's result,
            // and the first's write already there.
            const PlannedComponent* earlier = nullptr;
            for (std::size_t p = update.FirstComponent; p < plannedComponents.size(); ++p)
            {
                if (plannedComponents[p].Layout == component)
                    earlier = &plannedComponents[p];
            }

            PlannedComponent slot;
            slot.Layout = component;
            slot.Offset = decoded.size();
            slot.Size = component->Size;
            decoded.resize(slot.Offset + component->Size);
            // Taken after the resize, which is why nothing holds one across it.
            const std::span<std::byte> target(decoded.data() + slot.Offset,
                                              component->Size);

            if (request.Prediction != nullptr && !spawned
                && request.Prediction->Intercepts(entity, component->Type))
            {
                slot.Sink = SnapshotSink::Prediction;
                if (request.Prediction->AuthoritativeBytes(component->Type).size()
                    != component->Size)
                {
                    result.Error = SnapshotApplyError::UnknownComponentStorage;
                    return result;
                }
                // Seeding the shadow the first time. A client adopts its pawn
                // only after snapshots have already been arriving for it, so
                // the authority's baseline already credits this machine with
                // values it has no reason to send again. The world's copy is
                // exactly those values, which makes it the only correct seed --
                // starting from the type's defaults would silently discard
                // everything said before the pawn became this machine's own.
                if (earlier != nullptr)
                {
                    std::memcpy(target.data(), decoded.data() + earlier->Offset,
                                component->Size);
                }
                else if (!request.Prediction->HasAuthoritativeState(component->Type))
                {
                    const ComponentId column =
                        world.GetComponentIdByType(component->Type);
                    const void* held = request.Interpolation != nullptr
                        ? request.Interpolation->TryAuthoritativeBytes(entity, component->Type)
                        : nullptr;
                    if (held == nullptr && world.HasComponent(entity, column))
                        held = world.GetComponentRaw(entity, column);
                    if (held != nullptr)
                    {
                        std::memcpy(target.data(), held, component->Size);
                    }
                    else if (!schema.WriteDefaultBytes(component->Type, target))
                    {
                        result.Error = SnapshotApplyError::UnknownComponentStorage;
                        return result;
                    }
                }
                else
                {
                    // A delta against what the authority last said, which is
                    // what the shadow already holds.
                    const std::span<const std::byte> shadow =
                        request.Prediction->AuthoritativeBytes(component->Type);
                    std::memcpy(target.data(), shadow.data(), component->Size);
                }
                if (!ReplicationDecodeComponent(*component, reader, target))
                {
                    result.Error = SnapshotApplyError::Truncated;
                    return result;
                }
                plannedComponents.push_back(slot);
                continue;
            }

            // Everything this machine mirrors rather than simulates. The pose is
            // held with the tick it describes instead of written, because the
            // tick it describes is behind the one about to be drawn, and writing
            // it now is what makes a mirrored entity step whenever its datagram
            // was late.
            // Never the pawn this machine simulates for itself, whether or not
            // it is currently correcting it: with prediction off the local pawn
            // still runs its own movement here, and holding its pose back would
            // leave the authority's word with nowhere to land.
            const bool ownPawn = request.Prediction != nullptr && !spawned
                              && request.Prediction->Predicts(entity);
            if (request.Interpolation != nullptr && !ownPawn && request.Interpolation->Intercepts(component->Type))
            {
                slot.Sink = SnapshotSink::Interpolation;
                const void* shadow =
                    spawned ? nullptr : request.Interpolation->TryAuthoritativeBytes(entity, component->Type);
                const ComponentId column = world.GetComponentIdByType(component->Type);
                if (shadow == nullptr && !spawned && world.HasComponent(entity, column))
                    shadow = world.GetComponentRaw(entity, column);
                if (earlier != nullptr)
                {
                    std::memcpy(target.data(), decoded.data() + earlier->Offset,
                                component->Size);
                }
                else if (shadow != nullptr)
                {
                    std::memcpy(target.data(), shadow, component->Size);
                }
                else if (!schema.WriteDefaultBytes(component->Type, target))
                {
                    result.Error = SnapshotApplyError::UnknownComponentStorage;
                    return result;
                }
                if (!ReplicationDecodeComponent(*component, reader, target))
                {
                    result.Error = SnapshotApplyError::Truncated;
                    return result;
                }
                slot.PresentInWorld =
                    earlier != nullptr
                    || (!spawned
                        && world.HasComponent(
                               entity, world.GetComponentIdByType(component->Type)));
                plannedComponents.push_back(slot);
                continue;
            }

            slot.Sink = SnapshotSink::World;
            const ComponentId column = world.GetComponentIdByType(component->Type);
            const bool present =
                earlier != nullptr
                || (!spawned && world.HasComponent(entity, column));
            slot.PresentInWorld = present;

            if (component->ToWire != nullptr)
            {
                if (staging.has_value())
                    staging->Reset(*component);
                else
                    staging.emplace(*component);
                const ReplicationDeferredReferences::Waiting* waiting =
                    !spawned && earlier == nullptr ? identity.Deferred().Find(entity, component->Type) : nullptr;
                if (earlier != nullptr)
                {
                    (void)staging->Assign(std::span(decoded).subspan(earlier->Offset, earlier->Size));
                }
                else if (waiting == nullptr || !staging->Assign(waiting->Image))
                {
                    // A delta lands on the wire image of what this machine holds,
                    // so the receiver's own value is translated before decoding.
                    codecLocal.assign(component->LocalSize, std::byte{});
                    const void* current = !spawned && world.HasComponent(entity, column)
                                              ? world.GetComponentRaw(entity, column)
                                              : nullptr;
                    if (current != nullptr)
                    {
                        std::memcpy(codecLocal.data(), current, component->LocalSize);
                    }
                    else if (!schema.WriteDefaultBytes(component->Type, codecLocal))
                    {
                        result.Error = SnapshotApplyError::UnknownComponentStorage;
                        return result;
                    }
                    const ReplicationWireContext context{ .Entities = &world, .Entity = entity,
                                                          .Client = &identity };
                    component->ToWire(context, codecLocal, *staging);
                }
                const ReplicationDecodeError decodeError =
                    ReplicationDecodeImage(*component, reader, *staging, &slot.FieldMask);
                if (decodeError != ReplicationDecodeError::None)
                {
                    result.Error = decodeError == ReplicationDecodeError::CountAboveMost
                                       ? SnapshotApplyError::CapExceeded
                                       : SnapshotApplyError::Truncated;
                    return result;
                }
                decoded.resize(slot.Offset);
                decoded.insert(decoded.end(), staging->Bytes().begin(), staging->Bytes().end());
                slot.Size = staging->Bytes().size();
                plannedComponents.push_back(slot);
                continue;
            }

            if (earlier != nullptr)
            {
                std::memcpy(target.data(), decoded.data() + earlier->Offset,
                            component->Size);
            }
            else if (!spawned && world.HasComponent(entity, column))
            {
                const void* current = world.GetComponentRaw(entity, column);
                if (current != nullptr)
                    std::memcpy(target.data(), current, component->Size);
                else if (!schema.WriteDefaultBytes(component->Type, target))
                {
                    result.Error = SnapshotApplyError::UnknownComponentStorage;
                    return result;
                }
            }
            else if (!schema.WriteDefaultBytes(component->Type, target))
            {
                result.Error = SnapshotApplyError::UnknownComponentStorage;
                return result;
            }

            if (!ReplicationDecodeComponent(*component, reader, target,
                                            &slot.FieldMask))
            {
                result.Error = SnapshotApplyError::Truncated;
                return result;
            }
            plannedComponents.push_back(slot);
        }

        bool anyRemoved = false;
        std::uint32_t removalCount = 0;
        if (!reader.ReadBool(anyRemoved))
        {
            result.Error = SnapshotApplyError::Truncated;
            return result;
        }
        if (anyRemoved && !reader.ReadBits(kComponentCountBits, removalCount))
        {
            result.Error = SnapshotApplyError::Truncated;
            return result;
        }
        if (removalCount > caps.MaxComponentsPerEntity)
        {
            result.Error = SnapshotApplyError::CapExceeded;
            return result;
        }
        update.FirstRemoval = plannedRemovals.size();
        update.RemovalCount = removalCount;
        for (std::uint32_t r = 0; r < removalCount; ++r)
        {
            std::uint32_t wireIndex = 0;
            if (!reader.ReadBits(kComponentIndexBits, wireIndex))
            {
                result.Error = SnapshotApplyError::Truncated;
                return result;
            }
            const ReplicatedComponent* component =
                layout.At(static_cast<std::uint8_t>(wireIndex));
            if (component == nullptr)
            {
                result.Error = SnapshotApplyError::UnknownComponent;
                return result;
            }
            plannedRemovals.push_back(component);
        }

        // What this spawn is going to be, decided here rather than at the write
        // where nothing may refuse. The prefab id is in the bytes just decoded,
        // so it costs a walk of this entity's own components; the resolve and
        // validation behind Prepare happen once per prefab per session.
        //
        // Not ready means deferred, never bare. An entity with its state and no
        // body is the failure this replaces: it looks like nothing at all, on
        // no particular frame. Deferring leaves the snapshot unacknowledged, so
        // the authority describes the entity again and the next attempt finds
        // whatever was missing.
        if (update.Spawned && !update.Deferred)
        {
            for (std::size_t c = 0; c < update.ComponentCount; ++c)
            {
                const PlannedComponent& slot =
                    plannedComponents[update.FirstComponent + c];
                if (slot.Layout->Type != ResolveComponentTypeId<NetSpawnPrefab>())
                    continue;
                NetSpawnPrefab prefab{};
                std::memcpy(&prefab, decoded.data() + slot.Offset, sizeof(prefab));
                update.Prefab = prefab.Scene;
                break;
            }

            if (update.Prefab.IsValid()
                && (request.Prefabs == nullptr
                    || request.Prefabs->Prepare(update.Prefab)
                           != NetPrefabReadiness::Ready))
            {
                update.Deferred = true;
                ++result.PrefabsDeferred;
            }
        }

        planned.push_back(update);
    }

    //-------------------------------------------------------------------------
    // Write. The snapshot has decoded in full, so nothing here can refuse.
    //-------------------------------------------------------------------------
    // Reused across the whole apply: a prefab spawn merges each component it
    // shares with the wire, and an allocation per component per spawn is a cost
    // a join should not pay.
    std::vector<std::byte> merged;
    // Components that travel as a wire image, translated back once every
    // entity this snapshot spawns exists, so one can name another that comes
    // later in the same message.
    struct CodecWrite
    {
        EntityId Entity;
        std::size_t Slot;
    };
    std::vector<CodecWrite> codecWrites;
    // Entities whose record named a zone, moved there once every write is done.
    std::vector<ZoneTransfer> zoneMoves;
    const auto release = [&](NetEntityId id) {
        return ReplicationReleaseClientEntity(identity, id, world, request.Prefabs, request.Interpolation, true);
    };
    // An identity this client never had is not an error: it can be an entity
    // destroyed before the client was ever told it existed.
    for (NetEntityId id : destroyed)
        if (release(id))
            ++result.EntitiesDestroyed;

    for (const PlannedEntityUpdate& update : planned)
    {
        // Read to keep the stream aligned, and nothing more. The authority
        // still holds it as unconfirmed, so it arrives again once this machine
        // can recognise it.
        if (update.Deferred)
            continue;

        EntityId entity = update.Local;
        if (update.Spawned)
        {
            StoragePartitionId partition{ request.Partition };
            if (update.ZoneNamed)
            {
                const std::optional<StoragePartitionId> resident =
                    ResidentPartitionOf(*request.Zones, update.Zone);
                if (!resident.has_value())
                {
                    ++result.ZoneDeferred;
                    continue;
                }
                partition = *resident;
            }
            // A prefab spawn instantiates the whole group and binds the wire
            // identity to its root; a bare spawn is one entity the snapshot's
            // components land on. Either way the identity is bound only once
            // there is something to bind it to, so a failed instantiation
            // leaves nothing behind and the authority describes it again.
            entity = update.Prefab.IsValid() && request.Prefabs != nullptr
                ? request.Prefabs->Instantiate(update.Prefab, world, partition)
                : world.CreateEntity(partition);
            if (!entity.IsValid())
            {
                ++result.PrefabsDeferred;
                continue;
            }
            identity.Bind(update.Id, entity);
            ++result.EntitiesSpawned;
        }
        else
        {
            // An authored entity meeting its wire identity for the first time.
            // The entity is the one the level load made; only the binding is
            // new, which is what keeps its zone, its authored components, and
            // every handle already held on it.
            if (update.BindIdentity)
                identity.Bind(update.Id, entity, true);
            ++result.EntitiesUpdated;
            if (update.ZoneNamed)
                zoneMoves.push_back(ZoneTransfer{ .Entity = entity, .Destination = update.Zone });
        }

        if (request.Interpolation != nullptr)
            CommitMirrored(*request.Interpolation, world, entity, result.Tick,
                           std::span(plannedComponents).subspan(update.FirstComponent, update.ComponentCount), decoded);

        for (std::uint32_t c = 0; c < update.ComponentCount; ++c)
        {
            const PlannedComponent& slot =
                plannedComponents[update.FirstComponent + c];
            const ReplicatedComponent& component = *slot.Layout;
            const std::span<const std::byte> value(decoded.data() + slot.Offset, slot.Size);

            switch (slot.Sink)
            {
            case SnapshotSink::Prediction:
            {
                const std::span<std::byte> shadow =
                    request.Prediction->AuthoritativeBytes(component.Type);
                std::memcpy(shadow.data(), value.data(), component.Size);
                request.Prediction->MarkSeen(component.Type);
                break;
            }
            case SnapshotSink::Interpolation:
            {
                // The component still has to exist, because presenting a pose
                // means writing into it every tick and nothing can be written
                // into a column the entity never gained. Seeded from the
                // authority's own value the first time, so a newly mirrored
                // entity appears where it belongs rather than at the origin and
                // then slides in from there.
                const bool posePresent = update.Spawned
                    ? world.HasComponent(
                          entity, world.GetComponentIdByType(component.Type))
                    : slot.PresentInWorld;
                if (!posePresent)
                {
                    const bool added = schema.ImportComponent(world, entity,
                                                              component.Type, value);
                    assert(added && "a component the read half accepted would not add");
                    (void)added;
                }
                break;
            }
            case SnapshotSink::World:
            {
                // For a spawn the plan could not know what the entity would
                // carry, because the entity did not exist yet: a prefab arrives
                // already holding much of what the snapshot is about to say.
                // What the wire carries is authoritative either way; only
                // whether to write or to add depends on this.
                const bool present = update.Spawned
                    ? world.HasComponent(
                          entity, world.GetComponentIdByType(component.Type))
                    : slot.PresentInWorld;

                // A replicated component the prefab does not carry is a
                // disagreement between the two ends about what this entity is.
                // The wire wins -- an authority's state is not optional -- but
                // it is counted and named, because the alternative is a body
                // silently missing a piece of itself.
                if (update.Spawned && update.Prefab.IsValid() && !present)
                {
                    if (result.PrefabComponentsAdded == 0)
                        result.FirstUnexpectedComponent = component.Name;
                    ++result.PrefabComponentsAdded;
                }

                // The staged image is only a whole answer when it was staged
                // from the receiver's own value. On a prefab spawn it was
                // staged from the type's defaults, so writing it whole would
                // erase everything the prefab set that the wire does not carry
                // -- an aim limit, a tuning handle, anything local-only. Merge
                // instead: the prefab underneath, the wire's own fields on top.
                if (component.FromWire != nullptr)
                {
                    codecWrites.push_back(
                        CodecWrite{ .Entity = entity, .Slot = update.FirstComponent + c });
                    break;
                }

                std::span<const std::byte> writing = value;
                if (present && update.Spawned && update.Prefab.IsValid())
                {
                    merged.assign(component.Size, std::byte{});
                    const void* held = world.GetComponentRaw(
                        entity, world.GetComponentIdByType(component.Type));
                    if (held != nullptr)
                        std::memcpy(merged.data(), held, component.Size);
                    for (std::size_t f = 0; f < component.Fields.size(); ++f)
                    {
                        if ((slot.FieldMask & (std::uint64_t{ 1 } << f)) == 0)
                            continue;
                        const ReplicatedField& field = component.Fields[f];
                        const std::size_t width =
                            field.Size * static_cast<std::size_t>(field.Count);
                        std::memcpy(merged.data() + field.Offset,
                                    value.data() + field.Offset, width);
                    }
                    writing = merged;
                }

                const bool wrote =
                    present
                        ? schema.SetComponentBytes(world, entity, component.Type, writing)
                        : schema.ImportComponent(world, entity, component.Type, writing);
                assert(wrote && "a component the read half accepted would not write");
                (void)wrote;
                break;
            }
            }
        }

        // What the entity stopped carrying. After the writes, because the same
        // snapshot can carry a component's new value and another's departure,
        // and the order the wire states is the order the authority meant.
        //
        // A component the entity does not have is not a failure: a peer told
        // about a removal it never saw the addition of is already in the state
        // the message describes.
        for (std::uint32_t r = 0; r < update.RemovalCount; ++r)
        {
            const ReplicatedComponent& gone =
                *plannedRemovals[update.FirstRemoval + r];
            if (world.IsRegistered(gone.Type))
            {
                if (schema.RemoveComponent(world, entity, gone.Type))
                    ++result.ComponentsRemoved;
            }
        }

        // Derived from the local transform that just arrived, and re-seeded on
        // every update so the pair stays consistent between the write and the
        // propagation that follows it. Without this an entity is correct in
        // state and invisible on screen: extraction and pose history both read
        // the world transform, and nothing else would ever create it here.
        SeedDerivedWorldTransform(world, entity);

    }

    // Translated onto the receiver's own value rather than defaults, so what
    // the codec does not carry -- and a prefab's settings on a spawn -- stays.
    std::vector<std::uint64_t> unresolved;
    const auto translate = [&](EntityId entity, const ReplicatedComponent& component,
                               std::span<const std::byte> image) {
        if (staging.has_value())
            staging->Reset(component);
        else
            staging.emplace(component);
        if (!staging->Assign(image))
        {
            identity.Deferred().Remember(entity, component.Type, {}, {});
            return;
        }
        const ComponentId column = world.GetComponentIdByType(component.Type);
        const bool present = world.HasComponent(entity, column);
        codecLocal.assign(component.LocalSize, std::byte{});
        const void* held = present ? world.GetComponentRaw(entity, column) : nullptr;
        if (held != nullptr)
            std::memcpy(codecLocal.data(), held, component.LocalSize);
        else
            (void)schema.WriteDefaultBytes(component.Type, codecLocal);
        unresolved.clear();
        const ReplicationWireContext context{ .Entities = &world, .Receiving = &world, .Entity = entity,
                                              .Client = &identity, .Unresolved = &unresolved };
        component.FromWire(context, *staging, codecLocal);
        const bool wrote = present ? schema.SetComponentBytes(world, entity, component.Type, codecLocal)
                                   : schema.ImportComponent(world, entity, component.Type, codecLocal);
        assert(wrote && "a component the read half accepted would not write");
        (void)wrote;
        identity.Deferred().Remember(entity, component.Type, image, unresolved);
    };
    for (const CodecWrite& pending : codecWrites)
    {
        const PlannedComponent& slot = plannedComponents[pending.Slot];
        translate(pending.Entity, *slot.Layout, std::span(decoded.data() + slot.Offset, slot.Size));
    }
    std::vector<ReplicationDeferredReferences::Waiting> bound;
    for (const ReplicationDeferredReferences::Waiting& waiting : identity.Deferred().All())
        if (std::ranges::any_of(waiting.Unresolved,
                                [&](std::uint64_t wire) { return identity.TryResolve(NetEntityId{ wire }).IsValid(); }))
            bound.push_back(waiting);
    for (const ReplicationDeferredReferences::Waiting& waiting : bound)
    {
        const ReplicatedComponent* component = layout.Find(waiting.Type);
        if (component == nullptr || !world.IsAlive(waiting.Holder)
            || !world.HasComponent(waiting.Holder, world.GetComponentIdByType(waiting.Type)))
        {
            identity.Deferred().Remember(waiting.Holder, waiting.Type, {}, {});
            continue;
        }
        translate(waiting.Holder, *component, waiting.Image);
    }

    // Moved after everything else so that a parent and its child arriving in
    // one snapshot both exist; a child's zone is its parent's, so it is moved
    // by its parent and refused on its own.
    if (!zoneMoves.empty())
    {
        std::vector<ZoneTransferOutcome> outcomes(zoneMoves.size(), ZoneTransferOutcome::Gone);
        request.Zones->MoveEntitiesToZones(zoneMoves, outcomes);
        for (std::size_t index = 0; index < zoneMoves.size(); ++index)
        {
            if (outcomes[index] == ZoneTransferOutcome::Moved)
                ++result.ZoneMoves;
            else if (outcomes[index] == ZoneTransferOutcome::DestinationNotResident)
                ++result.ZoneDeferred;
        }
    }

    // Every snapshot a predicting client applies is a chance to reconcile,
    // whether or not it mentioned the pawn. The pawn is absent exactly when the
    // authority has not moved it -- which is the case a client predicting
    // movement of its own is most likely to be wrong about, and the acknowledged
    // command tick has moved on regardless.
    if (request.Prediction != nullptr && request.Prediction->Predicted().IsValid())
        result.ReconcilePredicted = true;

    return result;
}
