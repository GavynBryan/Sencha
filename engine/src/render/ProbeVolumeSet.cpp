#include <render/ProbeVolumeSet.h>

#include <core/logging/LoggingProvider.h>
#include <render/pass/LightBindings.h>
#include <world/RuntimeWorld.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <span>

namespace
{
VolumePrecedence PrecedenceOf(const ProbeVolumeRecord& volume)
{
    const Vec3d size = volume.Grid.Bounds().Size();
    return { .Priority = volume.Priority, .CubicMetres = size.X * size.Y * size.Z, .StableIndex = volume.StableIndex };
}

bool HasEveryProbe(const ProbeVolumeRecord& volume)
{
    const std::size_t count = volume.Grid.PointCount();
    return count != 0 && volume.ShHalf.size() == count * kProbeShCoefficients * kProbeShChannels;
}
} // namespace

void ProbeVolumeSet::Setup(GpuImages images,
                           std::shared_ptr<LightBindings> bindings,
                           LoggingProvider* logging)
{
    Images = images;
    Bindings = std::move(bindings);
    Logging = logging;
}

void ProbeVolumeSet::AddVolumes(StoragePartitionId partition, const ProbeVolumeFile& file)
{
    if (!Images.IsValid() || Bindings == nullptr)
        return;
    ReleasePartition(partition);

    PartitionRecord& record = Partitions.emplace_back();
    record.Partition = partition;
    for (const ProbeVolumeRecord& volume : file.Volumes)
    {
        if (!HasEveryProbe(volume))
        {
            if (Logging != nullptr)
                Logging->GetLogger<ProbeVolumeSet>().Warn(
                    "probe volume {}: malformed SH payload, skipped", volume.StableIndex);
            continue;
        }

        if (const std::uint32_t slot = Slots.Acquire(); slot != ProbeVolumeSlotTable::kInvalidSlot)
        {
            if (std::optional<ResidentVolume> resident = Upload(volume, slot))
                record.Volumes.push_back(*resident);
        }
        else
            record.Waiting.push_back(volume);
    }

    if (Logging == nullptr)
        return;
    if (!record.Volumes.empty())
        Logging->GetLogger<ProbeVolumeSet>().Info("probe volumes resident: {} added ({} total)",
                                                  record.Volumes.size(), ResidentVolumeCount());
    // Those the retiring slots will serve are only a few frames late.
    if (const std::size_t waiting = WaitingVolumeCount(); !record.Waiting.empty() && waiting > Retiring.size())
        Logging->GetLogger<ProbeVolumeSet>().Warn(
            "{} probe volumes wait for one of {} slots ({} retiring): hemispheric fallback until then", waiting,
            kMaxActiveProbeVolumes, Retiring.size());
}

// The slot goes back when the upload fails: nothing was bound to it.
std::optional<ProbeVolumeSet::ResidentVolume> ProbeVolumeSet::Upload(const ProbeVolumeRecord& volume,
                                                                     std::uint32_t slot)
{
    const std::size_t planeHalves = static_cast<std::size_t>(volume.Grid.PointCount()) * kProbeShCoefficients;
    ResidentVolume resident;
    resident.Slot = slot;
    for (std::uint32_t channel = 0; channel < kProbeVolumeChannelCount; ++channel)
    {
        resident.Channels[channel] = Images.Create(ImageDesc{
            .Format = GpuFormat::Rgba16Float,
            .Extent = { volume.Grid.DimsX, volume.Grid.DimsY },
            .Depth = volume.Grid.DimsZ,
            .ViewKind = GpuImageViewKind::Volume,
            .DebugName = "Probe volume SH channel",
        });
        if (resident.Channels[channel].IsValid()
            && Images.Upload(resident.Channels[channel], volume.ShHalf.data() + channel * planeHalves,
                             planeHalves * sizeof(std::uint16_t)))
            continue;

        for (const ImageHandle& created : resident.Channels)
            if (created.IsValid())
                Images.Destroy(created);
        Slots.Release(slot);
        if (Logging != nullptr)
            Logging->GetLogger<ProbeVolumeSet>().Warn(
                "probe volume {}: GPU upload failed, volume dropped", volume.StableIndex);
        return std::nullopt;
    }

    Bindings->SetProbeVolume(slot, resident.Channels[0], resident.Channels[1], resident.Channels[2]);
    resident.Header = MakeGpuProbeVolume(volume.Grid, slot);
    resident.Precedence = PrecedenceOf(volume);
    return resident;
}

void ProbeVolumeSet::ReleasePartition(StoragePartitionId partition)
{
    const auto it = std::find_if(Partitions.begin(), Partitions.end(),
                                 [&](const PartitionRecord& record)
                                 { return record.Partition == partition; });
    if (it == Partitions.end())
        return;
    ReleaseVolumes(it->Volumes);
    Partitions.erase(it);
}

void ProbeVolumeSet::ReleaseAll()
{
    for (PartitionRecord& record : Partitions)
        ReleaseVolumes(record.Volumes);
    Partitions.clear();
}

// Nothing is torn down here. Deferring the image destroy protects the memory
// but says nothing about the identity: the slot number is what an in-flight
// frame's uniform header carries, and the shader resolves it into binding 2 at
// execution time. Handing the slot straight back would let a frame sample the
// next zone's volume through this zone's world-to-uvw mapping, and rewriting
// the descriptor to the dummy would mutate an element that frame is still
// dynamically using, which update-after-bind does not permit.
void ProbeVolumeSet::ReleaseVolumes(std::vector<ResidentVolume>& volumes)
{
    for (const ResidentVolume& volume : volumes)
    {
        Slots.BeginRetire(volume.Slot);
        Retiring.push_back(RetiringVolume{ volume, Retirement.Stamp() });
    }
    volumes.clear();
}

void ProbeVolumeSet::BeginFrame(GpuFrameRetirement retirement)
{
    Retirement = retirement;
    if (ReclaimRetired() > 0)
        PlaceWaiting();
}

std::size_t ProbeVolumeSet::ReclaimRetired()
{
    std::size_t reclaimed = 0;
    while (!Retiring.empty() && Retirement.IsRetired(Retiring.front().Stamp))
    {
        const ResidentVolume& volume = Retiring.front().Volume;
        // Descriptor first, then the images it named: binding 2 has no
        // partially-bound bit, so the element must point at the dummy before
        // its views become destroyable.
        if (Bindings != nullptr)
            Bindings->ResetProbeVolume(volume.Slot);
        if (Images.IsValid())
            for (const ImageHandle& channel : volume.Channels)
                if (channel.IsValid())
                    Images.Destroy(channel);
        Slots.Release(volume.Slot);
        Retiring.erase(Retiring.begin());
        ++reclaimed;
    }
    // The only way a live run can tell a working gate from a stalled one: slots that never come
    // back deny every zone that streams in behind them.
    if (reclaimed > 0 && Logging != nullptr)
        Logging->GetLogger<ProbeVolumeSet>().Info(
            "probe volume slots reclaimed: {} ({} still retiring)", reclaimed,
            Retiring.size());
    return reclaimed;
}

void ProbeVolumeSet::PlaceWaiting()
{
    for (PartitionRecord& record : Partitions)
    {
        auto next = record.Waiting.begin();
        for (; next != record.Waiting.end(); ++next)
        {
            const std::uint32_t slot = Slots.Acquire();
            if (slot == ProbeVolumeSlotTable::kInvalidSlot)
                break;
            if (std::optional<ResidentVolume> resident = Upload(*next, slot))
                record.Volumes.push_back(*resident);
        }
        record.Waiting.erase(record.Waiting.begin(), next);
    }
}

void ProbeVolumeSet::AppendActive(const StoragePartitionSet& partitions,
                                  RenderLightSet& lights) const
{
    const auto goesBefore = [](const ResidentVolume* a, const ResidentVolume* b) {
        return a->Precedence.GoesBefore(b->Precedence);
    };

    std::array<const ResidentVolume*, kMaxActiveProbeVolumes> ordered{};
    auto end = ordered.begin();
    for (const PartitionRecord& record : Partitions)
    {
        if (!partitions.Contains(record.Partition))
            continue;
        for (const ResidentVolume& volume : record.Volumes)
        {
            assert(end != ordered.end() && "every resident volume holds a slot");
            const auto place = std::upper_bound(ordered.begin(), end, &volume, goesBefore);
            std::move_backward(place, end, end + 1);
            *place = &volume;
            ++end;
        }
    }

    for (const ResidentVolume* volume : std::span(ordered.begin(), end))
        (void)lights.AddProbeVolume(volume->Header);
}

std::size_t ProbeVolumeSet::ResidentVolumeCount() const
{
    std::size_t count = 0;
    for (const PartitionRecord& record : Partitions)
        count += record.Volumes.size();
    return count;
}

std::size_t ProbeVolumeSet::WaitingVolumeCount() const
{
    std::size_t count = 0;
    for (const PartitionRecord& record : Partitions)
        count += record.Waiting.size();
    return count;
}

void AttachZoneProbes(ProbeVolumeSet& set, RuntimeZoneRecord& zone,
                      const ProbeVolumeFile& file)
{
    set.AddVolumes(zone.Partition, file);
    zone.Resources.Add<PartitionProbeResidency>(set, zone.Partition);
}
