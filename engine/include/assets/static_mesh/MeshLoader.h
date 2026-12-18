#pragma once

#include <assets/skinned_mesh/SkinnedMeshData.h>
#include <assets/static_mesh/MeshGeometry.h>

#include <cstddef>
#include <filesystem>
#include <span>
#include <string>

// The read half of the mesh container (SMSH). No engine state and no logging, so
// it runs on task threads: why a load failed is in `error`.
// A static load refuses a skinned file and a skinned load a static one.
[[nodiscard]] bool LoadMeshFromBytes(std::span<const std::byte> bytes, MeshGeometry& out,
                                     std::string* error = nullptr);
[[nodiscard]] bool LoadMeshFromFile(const std::filesystem::path& path, MeshGeometry& out,
                                    std::string* error = nullptr);

[[nodiscard]] bool LoadSkinnedMeshFromBytes(std::span<const std::byte> bytes, SkinnedMeshData& out,
                                            std::string* error = nullptr);
