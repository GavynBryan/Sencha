#pragma once

#include "mix/AudioMixer.h"

#include <audio/AudioBus.h>

#include <span>
#include <vector>

// What a sound on a bus is played at, once everything the bus is under is counted.
struct BusLevel
{
    float Gain = 1.0f;
    float LowPassHz = kUnfilteredHz;
};

// Gains multiply down the tree, a muted bus silences those under it, and the lowest low
// pass wins. One level per bus, in order, each parent being before its children.
void ComputeBusLevels(std::span<const AudioBus> buses, float masterGain, std::vector<BusLevel>& levels);
