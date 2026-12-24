#pragma once

#include <cstdint>

class ConsoleRegistry;
class World;

// Gives a World on a machine that presents its DecalMarks, and registers decals.max_pieces and decals.max_overlap.
void RegisterDecalMarks(World& world, ConsoleRegistry& console, std::uint32_t framesInFlight);
