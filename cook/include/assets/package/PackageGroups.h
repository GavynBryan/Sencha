#pragma once

#include <assets/package/PackageWriter.h>
#include <core/assets/AssetRef.h>

#include <span>
#include <string>
#include <string_view>
#include <vector>

class JsonValue;

// Part of a project's content that is packaged and mounted by itself, by the kinds of
// asset in it (docs/assets/pipeline.md, "Package groups").
struct PackageGroup
{
    std::string Name;
    std::vector<AssetType> Kinds;
};

// Every kind no group claims, so no project declares it.
inline constexpr std::string_view kSharedPackageGroup = "shared";

// The groups of a project that declares none: `client`, the kinds a server never reads.
[[nodiscard]] std::vector<PackageGroup> DefaultPackageGroups();

// A project file's `packageGroups`. False, with why in `error`, for a kind there is none of
// or that two groups claim, and for two groups of one name.
[[nodiscard]] bool ReadPackageGroups(const JsonValue& value, std::vector<PackageGroup>& out, std::string& error);

[[nodiscard]] bool HasPackageGroup(std::span<const PackageGroup> groups, std::string_view name);

// What goes in the package of one group: its assets, in the runs they were laid out in. The
// shared one also lists every other group's.
[[nodiscard]] PackageContents ContentsOfGroup(std::vector<PackagedRun> runs, std::span<const PackageGroup> groups,
                                              std::string_view name);
