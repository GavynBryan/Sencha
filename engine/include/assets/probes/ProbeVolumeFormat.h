#pragma once

#include <core/serialization/FourCC.h>
#include <math/spatial/GridTransform3d.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

// .sprobe, a zone's baked irradiance probes: a hashed chunk file (core/serialization/HashedChunkFile.h)
// whose layout docs/renderer/baked-lighting.md describes.
inline constexpr std::uint32_t kProbeFileMagic = MakeFourCC('S', 'P', 'R', 'B');
inline constexpr std::uint32_t kProbeFormatVersion = 2;

inline constexpr std::uint32_t kProbeChunkVolumeTable = MakeFourCC('V', 'O', 'L', 'S');
inline constexpr std::uint32_t kProbeChunkShL1 = MakeFourCC('S', 'H', 'L', '1');
inline constexpr std::uint32_t kProbeChunkValidity = MakeFourCC('V', 'L', 'D', 'T');
inline constexpr std::uint32_t kProbeChunkHash = MakeFourCC('H', 'A', 'S', 'H');

// Coefficient quads per probe per channel (L1 spherical harmonics).
inline constexpr std::uint32_t kProbeShCoefficients = 4;
inline constexpr std::uint32_t kProbeShChannels = 3;

struct ProbeVolumeRecord
{
    GridTransform3d Grid;
    // Selection precedence when volumes overlap: higher wins, then smaller
    // volume, then lower StableIndex. StableIndex is the volume's position in
    // cook order, so precedence cannot flicker between runs or reloads.
    std::int32_t Priority = 0;
    std::uint32_t StableIndex = 0;
    // fp16, kProbeShChannels planes of PointCount() * kProbeShCoefficients (c1x, c1y, c1z, c0).
    std::vector<std::uint16_t> ShHalf;
    // One bit per probe, LSB-first; empty when the file carried no chunk.
    std::vector<std::uint8_t> ValidityBits;
};

struct ProbeVolumeFile
{
    std::vector<ProbeVolumeRecord> Volumes;
};

// Empty when there is no volume, or one lacks a probe its grid names.
[[nodiscard]] std::vector<std::byte> EncodeProbeVolumeFile(const ProbeVolumeFile& file);
[[nodiscard]] bool DecodeProbeVolumeFile(std::span<const std::byte> bytes, ProbeVolumeFile& file, std::string* error);

// One bit per input byte (nonzero = set), LSB-first within each output byte.
std::vector<std::uint8_t> PackValidityBits(std::span<const std::uint8_t> flags);
bool ValidityBitSet(std::span<const std::uint8_t> bits, std::uint32_t index);
