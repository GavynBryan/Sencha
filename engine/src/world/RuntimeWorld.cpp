#include <world/RuntimeWorld.h>

#include <attach/AttachedLight.h>
#include <camera/CameraBobState.h>
#include <camera/CameraFovScale.h>
#include <camera/CameraShake.h>
#include <camera/CameraTiltState.h>
#include <components/ActiveCameraService.h>
#include <ecs/PartitionFollowers.h>
#include <ecs/Query.h>
#include <ecs/WorldComponentSchema.h>
#include <effects/AppliedEffects.h>
#include <world/RuntimeComponentSchema.h>
#include <world/held/HeldRecords.h>
#include <world/identity/PersistentEntityIndex.h>
#include <world/scene/SceneInstanceIndex.h>
#include <world/held/Held.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/SimulationAuthority.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHierarchy.h>
#include <zone/ZoneStateMemory.h>
#include <zone/ZoneStateStore.h>

#include <vector>

#include <algorithm>
#include <cassert>
#include <limits>

namespace
{
    // How MoveEntitiesToZones(World&) reaches the RuntimeWorld that owns the World.
    struct ZoneTransferRoute
    {
        RuntimeWorld* Runtime = nullptr;
    };

    void NoteIdentifiedMoves(void*, World& world, std::span<const EntityPartitionMove> moves)
    {
        PersistentEntityIndex* index = world.TryGetResource<PersistentEntityIndex>();
        if (index == nullptr || !world.IsRegistered<PersistentIdComponent>())
            return;
        for (const EntityPartitionMove& move : moves)
            if (world.IsAlive(move.Entity) && world.HasComponent<PersistentIdComponent>(move.Entity))
                index->NoteMoved(move.Previous, move.Current);
    }

    // An authored entity changing zone tells the store where it is: docs/zone/membership.md, "Saves". The
    // persistent partition is the world scene's scope, so an authored entity an attachment carries there is
    // held by the world scene as any zone holds a member.
    void RecordZoneTransfers(void* context, World& world, std::span<const EntityPartitionMove> moves)
    {
        const RuntimeWorld& runtime = *static_cast<const RuntimeWorld*>(context);
        ZoneStateStore* store = world.TryGetResource<ZoneStateStore>();
        if (store == nullptr || !world.IsRegistered<PersistentIdComponent>() || !IsSimulationAuthority(world))
            return;
        const auto scopeOf = [&](StoragePartitionId partition) {
            if (partition == PersistentStoragePartition)
                return runtime.PersistentStateScope();
            const RuntimeZoneRecord* zone = runtime.FindPartition(partition);
            return zone != nullptr ? zone->StateScope : ZoneStateScope{};
        };
        const bool holds = world.IsRegistered<Held>();
        for (const EntityPartitionMove& move : moves)
        {
            const ZoneStateScope from = scopeOf(move.Previous);
            const ZoneStateScope to = scopeOf(move.Current);
            if (!from.IsValid() || !to.IsValid() || !world.IsAlive(move.Entity)
                || (holds && world.HasComponent<Held>(move.Entity)))
                continue;
            const PersistentIdComponent* identity = world.TryGet<PersistentIdComponent>(move.Entity);
            if (identity != nullptr && IsAuthoredPersistentEntityId(identity->Id))
                store->RecordTransfer(from, to, identity->Id);
        }
    }
}

RuntimeWorld::RuntimeWorld(const WorldComponentSchema& schema)
{
    schema.Apply(Entities_);

    // Active-camera selection is simulation-scoped under one entity universe,
    // and component hooks must be able to reach World resources during teardown.
    Entities_.AddResource<ActiveCameraService>();
    // What the active camera presents on top of its pose: local to this
    // machine, never replicated, never read by the simulation.
    Entities_.AddResource<CameraShakeState>();
    Entities_.AddResource<CameraFovScaleState>();
    Entities_.AddResource<CameraBobState>();
    Entities_.AddResource<CameraTiltState>();
    Entities_.AddResource<AttachedLightState>();

    // Every driven world can resolve persistent identities; the identity
    // component's hooks maintain the index as zones import and detach.
    Entities_.AddResource<PersistentEntityIndex>();
    InstallHeldRecords(Entities_);
    InstallParentFollower(Entities_);

    RegisterEngineRelocation(Entities_);

    // Likewise scene instance groups: the component's own hooks keep the
    // index exact through streaming, spawning, and per-entity destruction.
    Entities_.AddResource<SceneInstanceIndex>();

    // Zone state memory: the import path suppresses recorded-destroyed
    // entities and the detach path below captures the deviation, so a zone
    // that streams out and back does not resurrect consumed content.
    Entities_.AddResource<ZoneStateStore>();
    (void)Entities_.GetResource<PartitionFollowers>().Register(this, &RecordZoneTransfers);
    Entities_.AddResource<ZoneTransferRoute>(ZoneTransferRoute{ this });
    (void)Entities_.GetResource<PartitionFollowers>().Register(nullptr, &NoteIdentifiedMoves);

    // Partition zero is persistent and never receives a RuntimeZoneRecord.
    ZonesByPartition_.resize(1);
    FrameViewScratch_.Entities = &Entities_;

    // Column version 0 is the "never written" sentinel Changed<T> compares
    // against. Starting the driven world at epoch 1 keeps writes made before
    // the first frame ends (startup, zone import) distinguishable from a
    // column no one has ever written.
    Entities_.AdvanceFrame();
}

RuntimeWorld::~RuntimeWorld()
{
    assert(!FrameViewLive_
           && "RuntimeWorld destroyed with a live FrameZoneView");
    assert(!ResidencyProcessing_
           && "RuntimeWorld destroyed during ZoneResidency processing");

    // Shutdown follows the same lifetime order as explicit detachment: entity
    // hooks run while simulation-scoped World resources and zone resources are
    // alive, then zone-scoped resources are destroyed. Persistent entities are
    // drained later by World teardown against the same World resources.
    for (std::size_t index = 1; index < ZonesByPartition_.size(); ++index)
    {
        if (ZonesByPartition_[index] == nullptr)
            continue;

        (void)Entities_.DestroyPartition(
            StoragePartitionId{ static_cast<std::uint16_t>(index) });
        ZonesByPartition_[index].reset();
    }
    PartitionByZone_.clear();
}

RuntimeZoneRecord& RuntimeWorld::BeginZoneImport(ZoneId zone)
{
    assert(!FrameViewLive_
           && "BeginZoneImport with a live FrameZoneView: import at the lifecycle drain");
    assert(!ResidencyProcessing_
           && "BeginZoneImport during ZoneResidency processing");
    assert(zone.IsValid() && "BeginZoneImport requires a valid ZoneId");
    assert(FindZone(zone) == nullptr
           && "BeginZoneImport received a duplicate ZoneId");

    const StoragePartitionId partition = AllocatePartition();
    auto record = std::make_unique<RuntimeZoneRecord>();
    record->Id = zone;
    record->Partition = partition;
    record->State = RuntimeZoneLoadState::Importing;
    record->Participation = ZoneParticipation{};

    RuntimeZoneRecord* result = record.get();
    ZonesByPartition_[partition.Value] = std::move(record);
    const auto [zoneIt, inserted] = PartitionByZone_.emplace(zone, partition);
    (void)zoneIt;
    assert(inserted && "BeginZoneImport failed to index a unique ZoneId");
    return *result;
}

bool RuntimeWorld::PublishZone(
    ZoneId zone,
    ZoneParticipation participation)
{
    assert(!FrameViewLive_
           && "PublishZone with a live FrameZoneView: publish at the lifecycle drain");
    assert(!ResidencyProcessing_
           && "PublishZone during ZoneResidency processing");

    RuntimeZoneRecord* record = FindZone(zone);
    if (record == nullptr || record->State != RuntimeZoneLoadState::Importing)
        return false;

    record->State = RuntimeZoneLoadState::Resident;
    record->Participation = participation;
    RecordAttached(*record);
    return true;
}

bool RuntimeWorld::CancelZoneImport(ZoneId zone)
{
    assert(!FrameViewLive_
           && "CancelZoneImport with a live FrameZoneView");
    assert(!ResidencyProcessing_
           && "CancelZoneImport during ZoneResidency processing");

    RuntimeZoneRecord* record = FindZone(zone);
    if (record == nullptr || record->State != RuntimeZoneLoadState::Importing)
        return false;

    const StoragePartitionId partition = record->Partition;
    ParkHeldRecords(Entities_, record->StateScope, IdentifiedEntitiesIn(Entities_, partition));
    (void)DispatchPartitionMoves(Entities_);
    (void)Entities_.DestroyPartition(partition);
    if (ZoneStateStore* store = Entities_.TryGetResource<ZoneStateStore>(); store != nullptr && record->StateScope.IsValid())
        store->AbandonResidency(record->StateScope);
    [[maybe_unused]] const std::size_t erased = PartitionByZone_.erase(zone);
    assert(erased == 1 && "Cancelled import was missing from ZoneId index");
    ZonesByPartition_[partition.Value].reset();
    ReleasePartition(partition);
    return true;
}

RuntimeZoneRecord& RuntimeWorld::AttachZone(
    ZoneId zone,
    ZoneParticipation participation)
{
    RuntimeZoneRecord& record = BeginZoneImport(zone);
    [[maybe_unused]] const bool published = PublishZone(zone, participation);
    assert(published && "AttachZone failed to publish a new import partition");
    return record;
}

RuntimeZoneRecord* RuntimeWorld::FindZone(ZoneId zone)
{
    if (!zone.IsValid())
        return nullptr;

    const auto it = PartitionByZone_.find(zone);
    if (it == PartitionByZone_.end())
        return nullptr;

    RuntimeZoneRecord* record = FindPartition(it->second);
    assert(record != nullptr && record->Id == zone);
    return record;
}

const RuntimeZoneRecord* RuntimeWorld::FindZone(ZoneId zone) const
{
    if (!zone.IsValid())
        return nullptr;

    const auto it = PartitionByZone_.find(zone);
    if (it == PartitionByZone_.end())
        return nullptr;

    const RuntimeZoneRecord* record = FindPartition(it->second);
    assert(record != nullptr && record->Id == zone);
    return record;
}

RuntimeZoneRecord* RuntimeWorld::FindPartition(StoragePartitionId partition)
{
    if (partition == PersistentStoragePartition
        || partition.Value >= ZonesByPartition_.size())
    {
        return nullptr;
    }
    return ZonesByPartition_[partition.Value].get();
}

const RuntimeZoneRecord* RuntimeWorld::FindPartition(
    StoragePartitionId partition) const
{
    if (partition == PersistentStoragePartition
        || partition.Value >= ZonesByPartition_.size())
    {
        return nullptr;
    }
    return ZonesByPartition_[partition.Value].get();
}

std::optional<ZoneId> RuntimeWorld::ZoneOf(EntityId entity) const
{
    if (!Entities_.IsAlive(entity))
        return std::nullopt;
    const RuntimeZoneRecord* record = FindPartition(Entities_.GetEntityPartition(entity));
    return record != nullptr ? std::optional<ZoneId>(record->Id) : std::nullopt;
}

bool RuntimeWorld::IsZoneResident(ZoneId zone) const
{
    const RuntimeZoneRecord* record = FindZone(zone);
    return record != nullptr && record->State == RuntimeZoneLoadState::Resident;
}

std::size_t RuntimeWorld::ZoneCount() const
{
    std::size_t count = 0;
    for (std::size_t index = 1; index < ZonesByPartition_.size(); ++index)
    {
        const RuntimeZoneRecord* record = ZonesByPartition_[index].get();
        if (record != nullptr && record->State == RuntimeZoneLoadState::Resident)
            ++count;
    }
    return count;
}

void RuntimeWorld::MoveEntitiesToZones(std::span<const ZoneTransfer> transfers,
                                       std::span<ZoneTransferOutcome> outcomes)
{
    assert((outcomes.empty() || outcomes.size() == transfers.size())
           && "MoveEntitiesToZones: one outcome per transfer");
    const auto classify = [&](const ZoneTransfer& transfer) {
        if (const std::optional<ZoneTransferOutcome> refused = ZoneTransferRefusal(Entities_, transfer.Entity))
            return *refused;
        StoragePartitionId partition = PersistentStoragePartition;
        if (transfer.Destination.IsValid())
        {
            const RuntimeZoneRecord* record = FindZone(transfer.Destination);
            if (record == nullptr || record->State != RuntimeZoneLoadState::Resident)
                return ZoneTransferOutcome::DestinationNotResident;
            partition = record->Partition;
        }
        return Entities_.MoveEntityToPartition(transfer.Entity, partition) ? ZoneTransferOutcome::Moved
                                                                           : ZoneTransferOutcome::AlreadyThere;
    };
    bool moved = false;
    for (std::size_t index = 0; index < transfers.size(); ++index)
    {
        const ZoneTransferOutcome outcome = classify(transfers[index]);
        moved = moved || outcome == ZoneTransferOutcome::Moved;
        if (!outcomes.empty())
            outcomes[index] = outcome;
    }
    if (moved)
        (void)DispatchPartitionMoves(Entities_);
}

std::optional<ZoneTransferOutcome> ZoneTransferRefusal(const World& world, EntityId entity)
{
    if (!world.IsAlive(entity))
        return ZoneTransferOutcome::Gone;
    if (world.IsRegistered<Parent>() && world.HasComponent<Parent>(entity))
        return ZoneTransferOutcome::Parented;
    if (world.IsRegistered<Held>() && world.HasComponent<Held>(entity))
        return ZoneTransferOutcome::Held;
    return std::nullopt;
}

void MoveEntitiesToZones(World& world, std::span<const ZoneTransfer> transfers,
                         std::span<ZoneTransferOutcome> outcomes)
{
    if (const ZoneTransferRoute* route = world.TryGetResource<ZoneTransferRoute>())
    {
        route->Runtime->MoveEntitiesToZones(transfers, outcomes);
        return;
    }
    assert((outcomes.empty() || outcomes.size() == transfers.size())
           && "MoveEntitiesToZones: one outcome per transfer");
    std::fill(outcomes.begin(), outcomes.end(), ZoneTransferOutcome::DestinationNotResident);
}

bool RuntimeWorld::MoveEntityToZone(EntityId entity, ZoneId destination)
{
    const ZoneTransfer transfer{ entity, destination };
    ZoneTransferOutcome outcome = ZoneTransferOutcome::Gone;
    MoveEntitiesToZones(std::span{ &transfer, 1 }, std::span{ &outcome, 1 });
    return outcome == ZoneTransferOutcome::Moved;
}

void RuntimeWorld::AppendResidentZones(std::vector<ZoneId>& out) const
{
    for (const std::unique_ptr<RuntimeZoneRecord>& record : ZonesByPartition_)
        if (record != nullptr && record->State == RuntimeZoneLoadState::Resident)
            out.push_back(record->Id);
}

bool RuntimeWorld::MoveEntityToPersistent(EntityId entity)
{
    return MoveEntityToZone(entity, ZoneId{});
}

bool RuntimeWorld::RequestParticipation(
    ZoneId zone,
    ZoneParticipation participation)
{
    const RuntimeZoneRecord* record = FindZone(zone);
    if (record == nullptr || record->State != RuntimeZoneLoadState::Resident)
        return false;

    for (ParticipationRequest& request : ParticipationRequests_)
    {
        if (request.Zone == zone)
        {
            request.Participation = participation;
            return true;
        }
    }

    ParticipationRequests_.push_back(ParticipationRequest{ zone, participation });
    return true;
}

bool RuntimeWorld::RequestDetach(ZoneId zone)
{
    const RuntimeZoneRecord* record = FindZone(zone);
    if (record == nullptr || record->State != RuntimeZoneLoadState::Resident)
        return false;

    if (std::find(DetachRequests_.begin(), DetachRequests_.end(), zone)
        == DetachRequests_.end())
    {
        DetachRequests_.push_back(zone);
    }
    return true;
}

void RuntimeWorld::FlushLifecycleRequests()
{
    assert(!FrameViewLive_
           && "FlushLifecycleRequests with a live FrameZoneView");
    assert(!ResidencyProcessing_
           && "FlushLifecycleRequests during ZoneResidency processing");

    for (const ParticipationRequest& request : ParticipationRequests_)
    {
        RuntimeZoneRecord* record = FindZone(request.Zone);
        if (record == nullptr || record->State != RuntimeZoneLoadState::Resident)
            continue;

        const ZoneParticipation previous = record->Participation;
        if (previous == request.Participation)
            continue;

        record->Participation = request.Participation;
        RecordParticipationChange(
            *record,
            previous,
            request.Participation);
    }
    ParticipationRequests_.clear();

    // Detach wins over any participation request in the same drain window. The
    // pending transition is coalesced to one final Detaching visit.
    for (ZoneId zone : DetachRequests_)
    {
        RuntimeZoneRecord* record = FindZone(zone);
        if (record == nullptr || record->State != RuntimeZoneLoadState::Resident)
            continue;

        const ZoneParticipation previous = record->Participation;
        record->State = RuntimeZoneLoadState::Detaching;
        record->Participation = ZoneParticipation{};
        RecordDetaching(*record, previous);
    }
    DetachRequests_.clear();
}

std::span<const ZoneResidencyChange>
RuntimeWorld::PendingResidencyChanges() const
{
    return { PendingChanges_.data(), PendingChanges_.size() };
}

std::span<const ZoneResidencyChange>
RuntimeWorld::BeginResidencyProcessing()
{
    assert(!FrameViewLive_
           && "BeginResidencyProcessing with a live FrameZoneView");
    assert(!ResidencyProcessing_
           && "BeginResidencyProcessing called twice without finalization");

    ProcessingChanges_.clear();
    ProcessingChanges_.swap(PendingChanges_);
    ResidencyProcessing_ = true;
    return { ProcessingChanges_.data(), ProcessingChanges_.size() };
}

void RuntimeWorld::FinalizeResidencyProcessing()
{
    assert(ResidencyProcessing_
           && "FinalizeResidencyProcessing without a processing batch");
    assert(!FrameViewLive_
           && "FinalizeResidencyProcessing with a live FrameZoneView");

    // Before any departing partition goes, so whatever follows an entity that
    // moved out of one this frame leaves with it.
    for (const ZoneResidencyChange& change : ProcessingChanges_)
        if (change.Kind == ZoneResidencyChangeKind::Detaching)
            if (const RuntimeZoneRecord* record = FindPartition(change.Partition))
                ParkHeldRecords(Entities_, record->StateScope, IdentifiedEntitiesIn(Entities_, change.Partition));
    SettleHeldRecords(Entities_);
    (void)SettleAppliedEffects(Entities_);
    (void)DispatchPartitionMoves(Entities_);

    for (const ZoneResidencyChange& change : ProcessingChanges_)
    {
        if (change.Kind != ZoneResidencyChangeKind::Detaching)
            continue;

        RuntimeZoneRecord* record = FindPartition(change.Partition);
        if (record == nullptr)
            continue;

        assert(record->Id == change.Zone);
        assert(record->State == RuntimeZoneLoadState::Detaching);

        // While the zone's entities are still alive: the moment "unload" stops
        // meaning "forget".
        if (record->CapturedAtDetach)
            CaptureZoneState(Entities_, record->StateScope, IdentifiedEntitiesIn(Entities_, change.Partition),
                             ZoneCapture::Detach);

        // Backend scenes receive the residency batch before this point. Entity
        // hooks then run through the ordinary World destruction path while
        // simulation-scoped World resources and zone resources are still alive.
        (void)Entities_.DestroyPartition(change.Partition);
        [[maybe_unused]] const std::size_t erased = PartitionByZone_.erase(change.Zone);
        assert(erased == 1 && "Detaching zone was missing from ZoneId index");
        ZonesByPartition_[change.Partition.Value].reset();
        ReleasePartition(change.Partition);
    }

    ProcessingChanges_.clear();
    ResidencyProcessing_ = false;
}

const FrameZoneView& RuntimeWorld::BuildFrameView()
{
    assert(!ResidencyProcessing_
           && "BuildFrameView before residency finalization");
    assert(!FrameViewLive_
           && "BuildFrameView called twice without EndFrameView");

    FrameViewScratch_.Visible.Clear();
    FrameViewScratch_.Physics.Clear();
    FrameViewScratch_.Logic.Clear();
    FrameViewScratch_.Audio.Clear();
    FrameViewScratch_.Resident.Clear();

    FrameViewScratch_.Resident.Add(PersistentStoragePartition);
    FrameViewScratch_.Visible.Add(PersistentStoragePartition);
    FrameViewScratch_.Physics.Add(PersistentStoragePartition);
    FrameViewScratch_.Logic.Add(PersistentStoragePartition);
    FrameViewScratch_.Audio.Add(PersistentStoragePartition);

    // Slot order is stable and dense, giving every domain deterministic
    // partition iteration without sorting or allocation in query execution.
    for (std::size_t index = 1; index < ZonesByPartition_.size(); ++index)
    {
        const RuntimeZoneRecord* record = ZonesByPartition_[index].get();
        if (record == nullptr || record->State != RuntimeZoneLoadState::Resident)
            continue;

        FrameViewScratch_.Resident.Add(record->Partition);
        if (record->Participation.Visible)
            FrameViewScratch_.Visible.Add(record->Partition);
        if (record->Participation.Physics)
            FrameViewScratch_.Physics.Add(record->Partition);
        if (record->Participation.Logic)
            FrameViewScratch_.Logic.Add(record->Partition);
        if (record->Participation.Audio)
            FrameViewScratch_.Audio.Add(record->Partition);
    }

    FrameViewLive_ = true;
    return FrameViewScratch_;
}

void RuntimeWorld::EndFrameView()
{
    assert(FrameViewLive_ && "EndFrameView called without a live FrameZoneView");
    FrameViewLive_ = false;

    // Closing the view closes the frame's change epoch with it. Writes are
    // stamped with the frame that produced them, so a system running next
    // frame can ask Changed<T> what moved during this one. Without the
    // advance every write in the process shares one frame number and no
    // consumer can tell them apart.
    Entities_.AdvanceFrame();
}

StoragePartitionId RuntimeWorld::AllocatePartition()
{
    if (!FreePartitions_.empty())
    {
        const std::uint16_t value = FreePartitions_.back();
        FreePartitions_.pop_back();
        assert(value != 0);
        assert(value < ZonesByPartition_.size());
        assert(ZonesByPartition_[value] == nullptr);
        return StoragePartitionId{ value };
    }

    assert(ZonesByPartition_.size()
               <= static_cast<std::size_t>(
                   std::numeric_limits<std::uint16_t>::max())
           && "RuntimeWorld exhausted StoragePartitionId values");

    const auto value = static_cast<std::uint16_t>(ZonesByPartition_.size());
    ZonesByPartition_.push_back(nullptr);
    return StoragePartitionId{ value };
}

void RuntimeWorld::ReleasePartition(StoragePartitionId partition)
{
    assert(partition != PersistentStoragePartition);
    assert(partition.Value < ZonesByPartition_.size());
    assert(ZonesByPartition_[partition.Value] == nullptr);
    FreePartitions_.push_back(partition.Value);
}

ZoneResidencyChange* RuntimeWorld::FindPendingChange(
    StoragePartitionId partition)
{
    for (ZoneResidencyChange& change : PendingChanges_)
        if (change.Partition == partition)
            return &change;
    return nullptr;
}

void RuntimeWorld::RecordAttached(const RuntimeZoneRecord& record)
{
    assert(FindPendingChange(record.Partition) == nullptr);
    PendingChanges_.push_back(ZoneResidencyChange{
        ZoneResidencyChangeKind::Attached,
        record.Id,
        record.Partition,
        ZoneParticipation{},
        record.Participation,
    });
}

void RuntimeWorld::RecordParticipationChange(
    const RuntimeZoneRecord& record,
    ZoneParticipation previous,
    ZoneParticipation current)
{
    ZoneResidencyChange* existing = FindPendingChange(record.Partition);
    if (existing == nullptr)
    {
        PendingChanges_.push_back(ZoneResidencyChange{
            ZoneResidencyChangeKind::ParticipationChanged,
            record.Id,
            record.Partition,
            previous,
            current,
        });
        return;
    }

    if (existing->Kind == ZoneResidencyChangeKind::Detaching)
        return;

    existing->Current = current;
    if (existing->Kind == ZoneResidencyChangeKind::ParticipationChanged
        && existing->Previous == existing->Current)
    {
        const StoragePartitionId partition = existing->Partition;
        std::erase_if(
            PendingChanges_,
            [partition](const ZoneResidencyChange& change) {
                return change.Partition == partition;
            });
    }
}

void RuntimeWorld::RecordDetaching(
    const RuntimeZoneRecord& record,
    ZoneParticipation previous)
{
    ZoneResidencyChange* existing = FindPendingChange(record.Partition);
    if (existing == nullptr)
    {
        PendingChanges_.push_back(ZoneResidencyChange{
            ZoneResidencyChangeKind::Detaching,
            record.Id,
            record.Partition,
            previous,
            ZoneParticipation{},
        });
        return;
    }

    if (existing->Kind == ZoneResidencyChangeKind::Attached)
        existing->Previous = existing->Current;

    existing->Kind = ZoneResidencyChangeKind::Detaching;
    existing->Current = ZoneParticipation{};
}
