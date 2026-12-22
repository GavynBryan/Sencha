#include "BusLevels.h"

#include <math/FiniteOr.h>

#include <algorithm>

void ComputeBusLevels(std::span<const AudioBus> buses, float masterGain, std::vector<BusLevel>& levels)
{
    levels.clear();
    for (const AudioBus& bus : buses)
    {
        const BusLevel over = bus.Parent ? levels[*bus.Parent] : BusLevel{ .Gain = FiniteOr(masterGain, 0.0f) };
        const float gain = bus.Muted ? 0.0f : FiniteOr(bus.Volume * bus.PlayerVolume, 0.0f);
        levels.push_back({ .Gain = over.Gain * gain, .LowPassHz = std::min(over.LowPassHz, bus.LowPassHz) });
    }
}
