#include "BusLevels.h"

#include <math/FiniteOr.h>

#include <algorithm>

namespace
{
    float SilentUnlessPositive(float volume)
    {
        return std::max(0.0f, FiniteOr(volume, 0.0f));
    }
}

void ComputeBusLevels(std::span<const AudioBus> buses, float masterGain, std::vector<BusLevel>& levels)
{
    levels.clear();
    for (const AudioBus& bus : buses)
    {
        const BusLevel over = bus.Parent ? levels[*bus.Parent] : BusLevel{ .Gain = SilentUnlessPositive(masterGain) };
        const float gain = bus.Muted ? 0.0f : SilentUnlessPositive(bus.Volume) * SilentUnlessPositive(bus.PlayerVolume)
                * SilentUnlessPositive(bus.ChangeGain);
        levels.push_back({ .Gain = over.Gain * gain, .LowPassHz = std::min({ over.LowPassHz, bus.LowPassHz, bus.ChangeLowPassHz }),
                           .Pitch = over.Pitch * bus.ChangePitch,
                           .RoomShare = bus.Rings ? 1.0f : over.RoomShare * gain });
    }
}
