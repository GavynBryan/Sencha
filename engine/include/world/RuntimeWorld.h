#pragma once

#include <ecs/StoragePartitionId.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <world/ResourceRegistry.h>
#include <zone/ZoneId.h>
#include <zone/ZoneParticipation.h>
#include <zone/ZoneStateScope.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

class WorldComponentSchema;

// Runtime partition zero is reserved for entities whose lifetime is the whole
// simulation rather than one streamed zone.
inline constexpr StoragePartitionId PersistentStoragePartition =
    StoragePartitionId::Default();

enum class RuntimeZoneLoadState : std::uint8_t
{
    Loading,
    Importing,
    Resident,
    Detaching,
};

enum class ZoneResidencyChangeKind : std::uint8_t
{
    Attached,
    ParticipationChanged,
    Detaching,
};

struct ZoneResidencyChange
{
    ZoneResidencyChangeKind Kind = ZoneResidencyChangeKind::Attached;
    ZoneId Zone;
    StoragePartitionId Partition = PersistentStoragePartition;
    ZoneParticipation Previous;
    ZoneParticipation Current;
};

// One root's move into a zone. Membership is the storage partition; this is the
// one way a live entity changes zone (docs/zone/membership.md).
struct ZoneTransfer
{
    EntityId Entity;
    // Invalid names the persistent partition.
    ZoneId Destination;
};

enum class ZoneTransferOutcome : std::uint8_t
{
    Moved,
    AlreadyThere,
    Gone,
    // A child's zone is its parent's.
    Parented,
    // A held record's zone is its holder's.
    Held,
    DestinationNotResident,
};

// One frame's stable participation view over a single entity World. The
// persistent partition is included in every domain set by construction.
struct FrameZoneView
{
    World* Entities = nullptr;
    StoragePartitionSet Visible;
    StoragePartitionSet Physics;
    StoragePartitionSet Logic;
    StoragePartitionSet Audio;
    StoragePartitionSet Resident;
};

// Runtime metadata and strictly zone-scoped resources for one resident zone.
// Backend handles and entity-indexed state do not belong here.
struct RuntimeZoneRecord
{
    ZoneId Id;
    StoragePartitionId Partition = PersistentStoragePartition;
    RuntimeZoneLoadState State = RuntimeZoneLoadState::Resident;
    ZoneParticipation Participation;
    // What the zone was imported under; its detach captures into the same.
    ZoneStateScope StateScope;
    // False when the level it belongs to is about to be forgotten, so its detach captures nothing.
    bool CapturedAtDetach = true;
    ResourceRegistry Resources;
};

// One runtime entity universe with streamed zones represented as storage
// partitions. This is the cutover replacement for per-zone runtime registries.
class RuntimeWorld
{
public:
    explicit RuntimeWorld(const WorldComponentSchema& schema);
    ~RuntimeWorld();

    RuntimeWorld(const RuntimeWorld&) = delete;
    RuntimeWorld& operator=(const RuntimeWorld&) = delete;
    RuntimeWorld(RuntimeWorld&&) = delete;
    RuntimeWorld& operator=(RuntimeWorld&&) = delete;

    [[nodiscard]] World& Entities() { return Entities_; }
    [[nodiscard]] const World& Entities() const { return Entities_; }

    // Allocates a hidden storage partition for owner-thread import. Importing
    // zones are addressable for the importer but absent from residency batches
    // and every frame domain until PublishZone succeeds.
    RuntimeZoneRecord& BeginZoneImport(ZoneId zone);
    bool PublishZone(
        ZoneId zone,
        ZoneParticipation participation = {});
    bool CancelZoneImport(ZoneId zone);

    // Convenience for already-built owner-thread content. Equivalent to begin
    // followed immediately by publish.
    RuntimeZoneRecord& AttachZone(
        ZoneId zone,
        ZoneParticipation participation = {});

    [[nodiscard]] RuntimeZoneRecord* FindZone(ZoneId zone);
    [[nodiscard]] const RuntimeZoneRecord* FindZone(ZoneId zone) const;
    [[nodiscard]] RuntimeZoneRecord* FindPartition(StoragePartitionId partition);
    [[nodiscard]] const RuntimeZoneRecord* FindPartition(
        StoragePartitionId partition) const;

    // The zone whose partition holds a live entity; nullopt for a dead entity or
    // one in the persistent partition, which belongs to no zone.
    [[nodiscard]] std::optional<ZoneId> ZoneOf(EntityId entity) const;

    [[nodiscard]] bool IsZoneResident(ZoneId zone) const;
    // Appends every resident zone.
    void AppendResidentZones(std::vector<ZoneId>& out) const;

    // The zone store scope of what the level imported into the persistent
    // partition (its world scene), or invalid when it imported nothing there.
    void SetPersistentStateScope(ZoneStateScope scope) { PersistentStateScope_ = scope; }
    [[nodiscard]] ZoneStateScope PersistentStateScope() const { return PersistentStateScope_; }
    [[nodiscard]] std::size_t ZoneCount() const;

    // Owner thread, outside any query. Each moved root keeps its generational id
    // and signature; what follows it (PartitionFollowers) moves in the same
    // call. `outcomes`, when not empty, is the size of `transfers`. A move into
    // the persistent partition is refused for the same reasons as any other.
    void MoveEntitiesToZones(std::span<const ZoneTransfer> transfers,
                             std::span<ZoneTransferOutcome> outcomes = {});
    bool MoveEntityToZone(EntityId entity, ZoneId destination);
    bool MoveEntityToPersistent(EntityId entity);

    // Requests are legal while a frame view or residency batch is live. They do
    // not mutate current participation. FlushLifecycleRequests applies the
    // coalesced requests at the next owner-thread lifecycle drain.
    bool RequestParticipation(ZoneId zone, ZoneParticipation participation);
    bool RequestDetach(ZoneId zone);
    void FlushLifecycleRequests();

    [[nodiscard]] std::span<const ZoneResidencyChange> PendingResidencyChanges()
        const;
    [[nodiscard]] std::span<const ZoneResidencyChange>
        BeginResidencyProcessing();
    void FinalizeResidencyProcessing();

    // Returns reusable runtime-owned scratch. StoragePartitionSet capacity is
    // retained across frames, so steady-state view construction allocates
    // nothing. The reference is valid until EndFrameView.
    [[nodiscard]] const FrameZoneView& BuildFrameView();

    // Ends the view and advances the entity world's change epoch, so the pair
    // brackets one frame of writes for Changed<T>.
    void EndFrameView();

private:
    struct ParticipationRequest
    {
        ZoneId Zone;
        ZoneParticipation Participation;
    };

    StoragePartitionId AllocatePartition();
    void ReleasePartition(StoragePartitionId partition);

    ZoneResidencyChange* FindPendingChange(StoragePartitionId partition);
    void RecordAttached(const RuntimeZoneRecord& record);
    void RecordParticipationChange(
        const RuntimeZoneRecord& record,
        ZoneParticipation previous,
        ZoneParticipation current);
    void RecordDetaching(
        const RuntimeZoneRecord& record,
        ZoneParticipation previous);

    World Entities_;

    // ZoneId lookup is O(1); partition lookup is a direct dense-array index.
    // Slot zero is permanently reserved for persistent entities and never
    // contains a RuntimeZoneRecord.
    std::unordered_map<ZoneId, StoragePartitionId> PartitionByZone_;
    std::vector<std::unique_ptr<RuntimeZoneRecord>> ZonesByPartition_;
    ZoneStateScope PersistentStateScope_;
    std::vector<std::uint16_t> FreePartitions_;

    std::vector<ParticipationRequest> ParticipationRequests_;
    std::vector<ZoneId> DetachRequests_;

    std::vector<ZoneResidencyChange> PendingChanges_;
    std::vector<ZoneResidencyChange> ProcessingChanges_;

    FrameZoneView FrameViewScratch_;
    bool ResidencyProcessing_ = false;
    bool FrameViewLive_ = false;
};

// Why MoveEntitiesToZones would not move `entity` wherever it sent it, asked
// before anything else acts on it; nullopt when it would.
[[nodiscard]] std::optional<ZoneTransferOutcome> ZoneTransferRefusal(const World& world, EntityId entity);

// MoveEntitiesToZones of the RuntimeWorld that drives `world`, for code that
// holds only the World. A World no RuntimeWorld drives has no zone resident.
void MoveEntitiesToZones(World& world, std::span<const ZoneTransfer> transfers,
                         std::span<ZoneTransferOutcome> outcomes = {});
