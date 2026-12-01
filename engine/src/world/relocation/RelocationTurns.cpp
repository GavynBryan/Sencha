#include <world/relocation/RelocationTurns.h>

#include <algorithm>

void RecordRelocationTurn(RelocationTurns& turns, std::uint32_t serial, float yaw)
{
    if (turns.Count == kRelocationTurnDepth)
    {
        turns.Floor = turns.Serials.Values[0];
        std::copy(std::begin(turns.Serials.Values) + 1, std::end(turns.Serials.Values),
                  std::begin(turns.Serials.Values));
        std::copy(std::begin(turns.Yaws.Values) + 1, std::end(turns.Yaws.Values), std::begin(turns.Yaws.Values));
        --turns.Count;
    }
    turns.Serials.Values[turns.Count] = serial;
    turns.Yaws.Values[turns.Count] = yaw;
    ++turns.Count;
}

std::optional<float> TurnBetween(const RelocationTurns& turns, std::uint32_t from, std::uint32_t to)
{
    if (SerialBefore(to, from) || SerialBefore(from, turns.Floor))
        return std::nullopt;
    float turn = 0.0f;
    for (std::uint32_t index = 0; index < std::min<std::uint32_t>(turns.Count, kRelocationTurnDepth); ++index)
    {
        const std::uint32_t serial = turns.Serials.Values[index];
        if (SerialBefore(from, serial) && !SerialBefore(to, serial))
            turn += turns.Yaws.Values[index];
    }
    return turn;
}
