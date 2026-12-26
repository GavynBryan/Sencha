#pragma once

#include <assets/package/PackageFileOutput.h>
#include <assets/package/PackageGroups.h>
#include <assets/package/PackageLayout.h>
#include <assets/package/PackageWriter.h>
#include <assets/runtime/ContentMount.h>
#include <assets/runtime/ContentRoot.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/logging/LoggingProvider.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/serialization/SceneSerializer.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

inline void WritePackageFile(const std::filesystem::path& file, const PackageContents& contents,
                             std::uint64_t volumeBytes = kDefaultPackageVolumeBytes)
{
    PackageFileOutput output(file);
    std::string error;
    EXPECT_TRUE(WritePackage(contents, volumeBytes, output, error)) << error;
}

// The assets of a cooked root, laid out as a package has them.
[[nodiscard]] inline std::vector<PackagedRun> LaidOut(const std::filesystem::path& root)
{
    LoggingProvider logging;
    ComponentSerializerRegistry serializers;
    RegisterEngineSceneSerializers(serializers);
    RuntimeAssets assets(logging, serializers);
    EXPECT_EQ(MountContentRoot(root, assets).Error, "");
    std::string error;
    return LayOutPackage(ReadContentRoot(root, error).Held, assets);
}

// A cooked root as a package for each of its groups, in `folder`: "shared.spak" and the rest.
inline void PackageByGroup(const std::filesystem::path& root, std::span<const PackageGroup> groups,
                           const std::filesystem::path& folder)
{
    std::vector<std::string_view> names{ kSharedPackageGroup };
    for (const PackageGroup& group : groups)
        names.push_back(group.Name);
    const std::vector<PackagedRun> runs = LaidOut(root);
    for (const std::string_view name : names)
        WritePackageFile(folder / (std::string(name) + ".spak"), ContentsOfGroup(runs, groups, name));
}
