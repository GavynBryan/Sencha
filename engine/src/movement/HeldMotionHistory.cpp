#include <movement/HeldMotionHistory.h>

#include <ecs/World.h>
#include <movement/HeldMotionKinds.h>

#include <algorithm>
#include <cstring>

namespace
{
// A kind's holds as one present byte and, when present, the component's bytes.
template <typename Visit>
void ForEachHolds(const World& world, Visit&& visit)
{
    const HeldMotionKinds* kinds = world.TryGetResource<HeldMotionKinds>();
    if (kinds == nullptr)
        return;
    for (const HeldMotionKind& kind : kinds->All())
    {
        const ComponentId column = world.GetComponentIdByType(kind.Holds);
        const ComponentMeta* meta = column != InvalidComponentId ? world.GetMeta(column) : nullptr;
        if (meta != nullptr)
            visit(column, meta->Size);
    }
}
} // namespace

void CopyHeldMotion(const World& world, EntityId character, std::vector<std::byte>& holds)
{
    holds.clear();
    ForEachHolds(world, [&](ComponentId column, std::size_t size) {
        const auto* bytes = static_cast<const std::byte*>(world.GetComponentRaw(character, column));
        holds.push_back(std::byte{ bytes != nullptr });
        if (bytes != nullptr)
            holds.insert(holds.end(), bytes, bytes + size);
    });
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
    CopyHeldMotion(world, character, entry.Holds);
}

bool HeldMotionHistory::Restore(World& world, EntityId character, std::uint64_t tick) const
{
    const Entry& entry = Entries[tick % kHeldMotionHistoryTicks];
    if (!entry.Kept || entry.Tick != tick || entry.Character != character)
        return false;
    PutBackHeldMotion(world, character, entry.Holds);
    return true;
}
