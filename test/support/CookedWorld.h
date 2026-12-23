#pragma once

#include "ReadBytes.h"

#include <core/assets/AssetPath.h>
#include <core/assets/AssetRef.h>
#include <zone/CookedWorldFile.h>
#include <zone/WorldPartitionManifest.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <string>

// The world a cook wrote to `file`; empty, with a failure, when it cannot be read.
[[nodiscard]] inline WorldPartitionManifest ReadCookedWorld(const std::filesystem::path& file)
{
    WorldPartitionManifest world;
    std::string error;
    EXPECT_TRUE(DecodeCookedWorld(ReadBytes(file), world, &error)) << file << ": " << error;
    return world;
}

// Where a cook of the content under `root` left the scene a cooked world names.
[[nodiscard]] inline std::filesystem::path CookedSceneFile(const std::filesystem::path& root, const AssetRef& scene)
{
    return root / ".cooked" / ContentRelativePath(scene.Path);
}
