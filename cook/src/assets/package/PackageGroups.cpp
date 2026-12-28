#include <assets/package/PackageGroups.h>

#include <core/json/JsonValue.h>

#include <algorithm>
#include <format>
#include <utility>

namespace
{
std::string_view GroupOf(AssetType kind, std::span<const PackageGroup> groups)
{
    for (const PackageGroup& group : groups)
        if (std::ranges::find(group.Kinds, kind) != group.Kinds.end())
            return group.Name;
    return kSharedPackageGroup;
}

bool ReadKinds(const JsonValue::Array& kinds, std::span<const PackageGroup> before, PackageGroup& group,
               std::string& error)
{
    for (const JsonValue& entry : kinds)
    {
        const std::string named = entry.IsString() ? entry.AsString() : std::string();
        AssetType kind = AssetType::Unknown;
        if (!AssetTypeFromString(named, kind))
        {
            error = std::format("package group '{}' names a kind of asset there is none of: '{}'", group.Name, named);
            return false;
        }
        const bool claimedHere = std::ranges::find(group.Kinds, kind) != group.Kinds.end();
        if (claimedHere || GroupOf(kind, before) != kSharedPackageGroup)
        {
            error = std::format("{} is claimed twice by the package groups, last by '{}'", named, group.Name);
            return false;
        }
        group.Kinds.push_back(kind);
    }
    return true;
}

bool ReadGroup(const JsonValue& value, std::span<const PackageGroup> before, PackageGroup& group, std::string& error)
{
    const JsonValue* name = value.IsObject() ? value.Find("name") : nullptr;
    const JsonValue* kinds = value.IsObject() ? value.Find("kinds") : nullptr;
    if (name == nullptr || !name->IsString() || name->AsString().empty() || kinds == nullptr || !kinds->IsArray())
    {
        error = "a package group needs a name and an array of kinds";
        return false;
    }
    group.Name = name->AsString();
    if (HasPackageGroup(before, group.Name))
    {
        error = group.Name == kSharedPackageGroup ? "the package group 'shared' is every kind no other group claims"
                                                  : std::format("two package groups are called '{}'", group.Name);
        return false;
    }
    return ReadKinds(kinds->AsArray(), before, group, error);
}
}

std::vector<PackageGroup> DefaultPackageGroups()
{
    return { { .Name = "client",
               .Kinds = { AssetType::StaticMesh, AssetType::SkinnedMesh, AssetType::Texture, AssetType::Audio,
                          AssetType::CompressedAudio, AssetType::ProbeVolume } } };
}

bool ReadPackageGroups(const JsonValue& value, std::vector<PackageGroup>& out, std::string& error)
{
    if (!value.IsArray())
    {
        error = "packageGroups must be an array";
        return false;
    }
    std::vector<PackageGroup> groups;
    for (const JsonValue& entry : value.AsArray())
    {
        PackageGroup group;
        if (!ReadGroup(entry, groups, group, error))
            return false;
        groups.push_back(std::move(group));
    }
    out = std::move(groups);
    return true;
}

bool HasPackageGroup(std::span<const PackageGroup> groups, std::string_view name)
{
    return name == kSharedPackageGroup || std::ranges::find(groups, name, &PackageGroup::Name) != groups.end();
}

PackageContents ContentsOfGroup(std::vector<PackagedRun> runs, std::span<const PackageGroup> groups,
                                std::string_view name)
{
    PackageContents contents;
    if (name == kSharedPackageGroup)
        for (const PackageGroup& group : groups)
            contents.OtherGroups.push_back({ .Group = group.Name, .Entries = {} });

    for (PackagedRun& run : runs)
    {
        PackagedRun kept;
        for (ContentRootAsset& asset : run)
        {
            const std::string_view group = GroupOf(asset.Entry.Type, groups);
            const auto listing = std::ranges::find(contents.OtherGroups, group, &PackageGroupListing::Group);
            if (group == name)
                kept.push_back(std::move(asset));
            else if (listing != contents.OtherGroups.end())
                listing->Entries.push_back(std::move(asset.Entry));
        }
        if (!kept.empty())
            contents.Runs.push_back(std::move(kept));
    }
    return contents;
}
