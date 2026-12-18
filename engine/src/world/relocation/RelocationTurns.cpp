#include <world/relocation/RelocationTurns.h>

#include <ecs/World.h>
#include <world/relocation/RelocationSerial.h>

#include <algorithm>

void StartRelocationTurns(World& world, EntityId entity)
{
    RelocationTurns* turns = world.IsRegistered<RelocationTurns>() ? world.TryGet<RelocationTurns>(entity) : nullptr;
    if (turns != nullptr && turns->Count == 0)
        turns->Floor = RelocationSerialOf(world, entity);
}

void RecordRelocationTurn(RelocationTurns& turns, std::uint32_t serial, const Quatf& rotation)
{
    if (turns.Count == kRelocationTurnDepth)
    {
        turns.Floor = turns.Serials.Values[0];
        std::copy(std::begin(turns.Serials.Values) + 1, std::end(turns.Serials.Values),
                  std::begin(turns.Serials.Values));
        std::copy(std::begin(turns.Rotations.Values) + 1, std::end(turns.Rotations.Values),
                  std::begin(turns.Rotations.Values));
        --turns.Count;
    }
    turns.Serials.Values[turns.Count] = serial;
    turns.Rotations.Values[turns.Count] = rotation;
    ++turns.Count;
}

std::optional<Quatf> TurnBetween(const RelocationTurns& turns, std::uint32_t from, std::uint32_t to)
{
    if (SerialBefore(to, from) || SerialBefore(from, turns.Floor))
        return std::nullopt;
    Quatf turn = Quatf::Identity();
    for (std::uint32_t index = 0; index < std::min<std::uint32_t>(turns.Count, kRelocationTurnDepth); ++index)
    {
        const std::uint32_t serial = turns.Serials.Values[index];
        if (SerialBefore(from, serial) && !SerialBefore(to, serial))
            turn = turns.Rotations.Values[index] * turn;
    }
    return turn;
}

std::optional<Quatf> TurnAt(const RelocationTurns& turns, std::uint32_t serial)
{
    for (std::uint32_t index = 0; index < std::min<std::uint32_t>(turns.Count, kRelocationTurnDepth); ++index)
        if (turns.Serials.Values[index] == serial)
            return turns.Rotations.Values[index];
    return std::nullopt;
}
