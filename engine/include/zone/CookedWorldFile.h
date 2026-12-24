#pragma once

#include <core/serialization/FourCC.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

struct WorldPartitionManifest;

// .swmap, a world as the world cook publishes it: a hashed chunk file (core/serialization/HashedChunkFile.h)
// around the world's manifest in its JSON form, each zone naming the cooked scene it loads.

inline constexpr std::uint32_t kCookedWorldFileMagic = MakeFourCC('S', 'W', 'M', 'P');
inline constexpr std::uint32_t kCookedWorldFormatVersion = 1;

inline constexpr std::uint32_t kCookedWorldChunkManifest = MakeFourCC('M', 'A', 'N', 'I');
inline constexpr std::uint32_t kCookedWorldChunkHash = MakeFourCC('H', 'A', 'S', 'H');

[[nodiscard]] std::vector<std::byte> EncodeCookedWorld(const WorldPartitionManifest& manifest);

[[nodiscard]] bool DecodeCookedWorld(std::span<const std::byte> bytes, WorldPartitionManifest& manifest,
                                     std::string* error);
