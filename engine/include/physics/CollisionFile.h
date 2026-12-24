#pragma once

#include <core/serialization/BinaryFormat.h>
#include <core/serialization/FourCC.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

// .scol, a zone's cooked collision: a hashed chunk file (core/serialization/HashedChunkFile.h) around one
// shape in the physics library's own binary form, which only the version that wrote it reads.

inline constexpr std::uint32_t kCollisionFileMagic = MakeFourCC('S', 'C', 'O', 'L');
inline constexpr std::uint32_t kCollisionFormatVersion = 1;

inline constexpr std::uint32_t kCollisionChunkBackend = MakeFourCC('J', 'O', 'L', 'T');
inline constexpr std::uint32_t kCollisionChunkShape = MakeFourCC('S', 'H', 'A', 'P');
inline constexpr std::uint32_t kCollisionChunkHash = MakeFourCC('H', 'A', 'S', 'H');

// The version of the physics library this build bakes and restores shapes with.
[[nodiscard]] std::uint32_t CollisionBackendVersion();

// `shape` is what BakeCollisionBlob returns. Empty when there is no shape.
[[nodiscard]] std::vector<std::byte> EncodeCollisionFile(std::span<const std::byte> shape);

// `shape` is what CollisionShapeCache::LoadBlob takes.
[[nodiscard]] bool DecodeCollisionFile(std::span<const std::byte> bytes, std::vector<std::byte>& shape,
                                       std::string* error);

// The physics library's version a whole .scol, or its first kCollisionBackendBytes,
// says wrote it. Zero when they are not of one.
inline constexpr std::size_t kCollisionBackendBytes =
    sizeof(BinaryHeader) + sizeof(ChunkHeader) + sizeof(std::uint32_t);
[[nodiscard]] std::uint32_t CollisionBackendIn(std::span<const std::byte> bytes);
