#include <movement/HeldMotionHistory.h>

#include <ecs/World.h>
#include <movement/HeldMotionKinds.h>

#include <algorithm>
#include <cstring>

namespace
{
// Each kind's component `Of` names -- its holds or its progress -- with its size.
template <typename Visit>
void ForEachKindColumn(const World& world, ComponentTypeId HeldMotionKind::* of, Visit&& visit)
{
    const HeldMotionKinds* kinds = world.TryGetResource<HeldMotionKinds>();
    if (kinds == nullptr)
        return;
    for (const HeldMotionKind& kind : kinds->All())
    {
        const ComponentId column = world.GetComponentIdByType(kind.*of);
        const ComponentMeta* meta = column != InvalidComponentId ? world.GetMeta(column) : nullptr;
        if (meta != nullptr)
            visit(kind, column, meta->Size);
    }
}

template <typename Visit>
void ForEachHolds(const World& world, Visit&& visit)
{
    ForEachKindColumn(world, &HeldMotionKind::Holds,
                      [&](const HeldMotionKind&, ComponentId column, std::size_t size) { visit(column, size); });
}

// Each component as one present byte and, when present, its bytes.
void CopyColumns(const World& world, EntityId character, ComponentTypeId HeldMotionKind::* of,
                 std::vector<std::byte>& out)
{
    out.clear();
    ForEachKindColumn(world, of, [&](const HeldMotionKind&, ComponentId column, std::size_t size) {
        const auto* bytes = static_cast<const std::byte*>(world.GetComponentRaw(character, column));
        out.push_back(std::byte{ bytes != nullptr });
        if (bytes != nullptr)
            out.insert(out.end(), bytes, bytes + size);
    });
}
} // namespace

void CopyHeldMotion(const World& world, EntityId character, std::vector<std::byte>& holds)
{
    CopyColumns(world, character, &HeldMotionKind::Holds, holds);
}

void PutBackHeldMotion(World& world, EntityId character, std::span<const std::byte> holds)
{
    std::size_t at = 0;
    ForEachHolds(world, [&](ComponentId column, std::size_t size) {
        if (at >= holds.size())
            return;
        const bool present = holds[at++] != std::byte{};
        if (!present || at + size > holds.size())
            return;
        const std::span<const std::byte> kept = holds.subspan(at, size);
        at += size;
        const auto* now = static_cast<const std::byte*>(std::as_const(world).GetComponentRaw(character, column));
        if (now != nullptr && !std::equal(kept.begin(), kept.end(), now))
            std::memcpy(world.GetComponentRaw(character, column), kept.data(), size);
    });
}

void HeldMotionHistory::Record(const World& world, EntityId character, std::uint64_t tick)
{
    Entry& entry = Entries[tick % kHeldMotionHistoryTicks];
    entry.Character = character;
    entry.Tick = tick;
    entry.Kept = true;
    CopyColumns(world, character, &HeldMotionKind::Holds, entry.Holds);
    CopyColumns(world, character, &HeldMotionKind::Progress, entry.Progress);
}

const HeldMotionHistory::Entry* HeldMotionHistory::Find(EntityId character, std::uint64_t tick) const
{
    const Entry& entry = Entries[tick % kHeldMotionHistoryTicks];
    return entry.Kept && entry.Tick == tick && entry.Character == character ? &entry : nullptr;
}

bool HeldMotionHistory::Restore(World& world, EntityId character, std::uint64_t tick) const
{
    const Entry* entry = Find(character, tick);
    if (entry == nullptr)
        return false;
    PutBackHeldMotion(world, character, entry->Holds);
    return true;
}

void HeldMotionHistory::KeepOwnProgress(World& world, EntityId character, std::uint64_t tick) const
{
    const Entry* entry = Find(character, tick);
    if (entry == nullptr)
        return;
    std::size_t at = 0;
    ForEachKindColumn(world, &HeldMotionKind::Progress, [&](const HeldMotionKind& kind, ComponentId, std::size_t size) {
        if (at >= entry->Progress.size())
            return;
        const bool present = entry->Progress[at++] != std::byte{};
        if (!present || at + size > entry->Progress.size())
            return;
        if (kind.KeepOwnProgress != nullptr)
            kind.KeepOwnProgress(world, character, entry->Progress.data() + at);
        at += size;
    });
}
