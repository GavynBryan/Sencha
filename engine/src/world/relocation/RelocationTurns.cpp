#include <world/relocation/RelocationTurns.h>

#include <ecs/World.h>
#include <world/relocation/RelocationSerial.h>

#include <algorithm>
#include <iterator>

namespace
{
    template <typename Ring>
    void DropOldest(Ring& ring)
    {
        std::copy(std::begin(ring.Values) + 1, std::end(ring.Values), std::begin(ring.Values));
    }

    // Of a ring with a bit for each entry, the oldest lowest.
    void DropOldest(std::uint32_t& bits) { bits >>= 1; }
}

void StartRelocationTurns(World& world, EntityId entity)
{
    RelocationTurns* turns = world.IsRegistered<RelocationTurns>() ? world.TryGet<RelocationTurns>(entity) : nullptr;
    if (turns != nullptr && turns->Count == 0)
        turns->Floor = RelocationSerialOf(world, entity);
}

void RecordRelocationTurn(RelocationTurns& turns, std::uint32_t serial, const RelocationTurnRecord& turn)
{
    if (turns.Count == kRelocationTurnDepth)
    {
        turns.Floor = turns.Serials.Values[0];
        DropOldest(turns.Serials);
        DropOldest(turns.Rotations);
        DropOldest(turns.AimTurnsInFrame);
        DropOldest(turns.NeedsRightingBits);
        --turns.Count;
    }
    turns.Serials.Values[turns.Count] = serial;
    turns.Rotations.Values[turns.Count] = turn.Rotation;
    turns.AimTurnsInFrame.Values[turns.Count] = turn.AimTurnInFrame;
    if (turn.NeedsRighting)
        turns.NeedsRightingBits |= 1u << turns.Count;
    ++turns.Count;
}

std::optional<Quatf> AimTurnBetween(const RelocationTurns& turns, std::uint32_t from, std::uint32_t to)
{
    if (SerialBefore(to, from) || SerialBefore(from, turns.Floor))
        return std::nullopt;
    Quatf turn = Quatf::Identity();
    for (std::uint32_t index = 0; index < std::min<std::uint32_t>(turns.Count, kRelocationTurnDepth); ++index)
    {
        const std::uint32_t serial = turns.Serials.Values[index];
        if (SerialBefore(from, serial) && !SerialBefore(to, serial))
            turn = turns.AimTurnsInFrame.Values[index] * turn;
    }
    return turn;
}

std::optional<RelocationTurnRecord> TurnRecordAt(const RelocationTurns& turns, std::uint32_t serial)
{
    for (std::uint32_t index = 0; index < std::min<std::uint32_t>(turns.Count, kRelocationTurnDepth); ++index)
        if (turns.Serials.Values[index] == serial)
            return RelocationTurnRecord{ .Rotation = turns.Rotations.Values[index],
                                         .AimTurnInFrame = turns.AimTurnsInFrame.Values[index],
                                         .NeedsRighting = ((turns.NeedsRightingBits >> index) & 1u) != 0 };
    return std::nullopt;
}
