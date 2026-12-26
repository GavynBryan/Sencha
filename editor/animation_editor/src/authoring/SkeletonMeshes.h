#pragma once

#include "authoring/AnatomyFit.h"

#include <functional>
#include <span>
#include <string>

class AssetRegistry;

struct SkeletonMesh
{
    std::string Path; // empty where the skeleton has none
    BoundFlesh Flesh;
};

// A mesh skinned to a skeleton: the one asked for if it is, else the first found of the project's.
using SkeletonMeshReader = std::function<SkeletonMesh(const std::string& skeletonPath, const std::string& wanted)>;

// Reads files until one is, those whose paths are most like the skeleton's first, so once a character and never a frame.
[[nodiscard]] SkeletonMesh ReadMeshOn(const AssetRegistry& registry, std::span<const std::string> meshes,
                                      const std::string& skeletonPath, const std::string& wanted);
