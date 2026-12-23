#pragma once

#include <core/serialization/FourCC.h>
#include <spatial/acoustic/AcousticZone.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

// .sacoustic, one zone's acoustics: a hashed chunk file (core/serialization/HashedChunkFile.h) whose
// layout docs/audio/acoustic-bake.md describes. A version bump means recook, never migrate.
inline constexpr std::uint32_t kAcousticFileMagic = MakeFourCC('S', 'A', 'C', 'O');
inline constexpr std::uint32_t kAcousticFormatVersion = 1;

struct AcousticZoneFile
{
    AcousticZone Zone;
    // The gameplay tags Zone.SurfaceMaterials picks from. The first is empty: no surface named.
    std::vector<std::string> SurfaceNames{ std::string{} };
};

// Empty when a write failed.
[[nodiscard]] std::vector<std::byte> EncodeAcousticZoneFile(const AcousticZoneFile& file);

// Refuses, with a reason, whatever could not be read safely later: an index out of range, lists
// whose lengths disagree, cells that are not one tree, a number that is not finite. Any thread.
[[nodiscard]] bool DecodeAcousticZoneFile(std::span<const std::byte> bytes, AcousticZoneFile& file,
                                          std::string* error = nullptr);
