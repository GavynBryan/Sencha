#include <assets/package/PackageLayout.h>

#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetContent.h>
#include <core/assets/AssetKindRegistry.h>
#include <core/logging/LoggingProvider.h>
#include <world/scene/SmapFormat.h>
#include <zone/CookedWorldFile.h>
#include <zone/WorldPartitionIndex.h>
#include <zone/WorldPartitionManifest.h>

#include <algorithm>
#include <cstddef>
#include <format>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>

namespace
{
// Position in the content root's assets.
using AssetIndex = std::size_t;

// Zones in the order a player who begins at the start zone can first need them, and then those
// no way leads to from there.
std::vector<ZoneId> ZonesByDistance(const WorldPartitionManifest& world)
{
    const WorldPartitionIndex index = WorldPartitionIndex::Build(world);
    std::vector<ZoneId> starts{ world.StartZone };
    for (const ZoneHeader& zone : world.Zones)
        starts.push_back(zone.Id);

    std::vector<ZoneId> ordered;
    const auto reach = [&](ZoneId zone) {
        if (index.ContainsZone(zone) && std::ranges::find(ordered, zone) == ordered.end())
            ordered.push_back(zone);
    };
    const auto reachThrough = [&](const auto& ways) {
        for (const auto& way : ways)
            if (LetsTravellerIn(way.Side, way.Directions))
                reach(way.OtherZone);
    };
    std::size_t next = 0;
    for (const ZoneId start : starts)
    {
        reach(start);
        for (; next < ordered.size(); ++next)
        {
            const ZoneId zone = ordered[next];
            reachThrough(index.DocksFrom(zone));
            reachThrough(index.LinksFrom(zone));
        }
    }
    return ordered;
}

class PackageLayout
{
public:
    PackageLayout(std::vector<ContentRootAsset> assets, const RuntimeAssets& mounted)
        : Assets(std::move(assets))
        , Mounted(mounted)
        , Log(mounted.Logging.GetLogger<PackageLayout>())
        , Uses(Assets.size())
        , IsLevel(Assets.size(), false)
        , Taken(Assets.size(), false)
    {
        for (AssetIndex at = 0; at < Assets.size(); ++at)
        {
            const AssetRecord* record = RecordOf(Assets[at].Entry);
            ByPath.emplace(record != nullptr ? record->Path : Assets[at].Entry.Path, at);
        }
    }

    std::vector<PackagedRun> Runs() &&
    {
        for (AssetIndex at = 0; at < Assets.size(); ++at)
            FindUses(at);
        ReportUnread();
        AddScenesNothingUses();

        std::vector<std::vector<AssetIndex>> runs{ TakeWhatNoLevelNeeds() };
        for (const AssetIndex level : Levels)
            runs.push_back(Take({ level }));

        std::vector<PackagedRun> packaged;
        for (const std::vector<AssetIndex>& run : runs)
        {
            PackagedRun assets;
            for (const AssetIndex at : run)
                assets.push_back(std::move(Assets[at]));
            if (!assets.empty())
                packaged.push_back(std::move(assets));
        }
        return packaged;
    }

private:
    // An asset that replaces another goes by the path of the one it replaced.
    const AssetRecord* RecordOf(const ContentManifestEntry& entry) const
    {
        const AssetRecord* record = Mounted.Registry.FindByPath(entry.Path);
        return record != nullptr ? record : Mounted.Registry.FindById(entry.Overrides);
    }

    std::optional<AssetIndex> Find(const AssetRef& ref) const
    {
        const AssetRecord* record = Mounted.Registry.Find(ref);
        const auto held = ByPath.find(record != nullptr ? record->Path : ref.Path);
        return held != ByPath.end() ? std::optional(held->second) : std::nullopt;
    }

    void FindUses(AssetIndex at)
    {
        const ContentManifestEntry& entry = Assets[at].Entry;
        const AssetRecord* record = RecordOf(entry);
        const AssetKindRegistration* kind = Mounted.Assets.Kinds().Find(entry.Type);
        if (record == nullptr || kind == nullptr)
            return;
        if (entry.Type == AssetType::World)
            AddLevelsOf(*record);
        else if (entry.Type == AssetType::Scene)
            AddUsesOfScene(at, *record);
        else if (kind->Stager != nullptr)
            AddUsesOfStaged(at, kind->Stager->LoadStaged(*record, *Mounted.Registry.CatalogSnapshot()));
    }

    void AddLevelsOf(const AssetRecord& record)
    {
        WorldPartitionManifest world;
        std::vector<std::byte> bytes;
        std::string error;
        if (!ReadAssetBytes(record, bytes, error) || !DecodeCookedWorld(bytes, world, &error))
            return NoteUnread(record.Path, error);
        AddLevel(world.CookedWorldSceneRef);
        for (const ZoneId zone : ZonesByDistance(world))
            AddLevel(FindZoneHeader(world, zone)->CookedSceneRef);
    }

    void AddLevel(const AssetRef& scene)
    {
        if (const std::optional<AssetIndex> at = Find(scene); at && !IsLevel[*at])
        {
            IsLevel[*at] = true;
            Levels.push_back(*at);
        }
    }

    void AddUsesOfScene(AssetIndex at, const AssetRecord& record)
    {
        // Its metadata alone, which a build without the game's components reads too.
        SmapContents scene;
        std::vector<std::byte> bytes;
        std::string error;
        SmapError refused;
        if (!ReadAssetBytes(record, bytes, error))
            return NoteUnread(record.Path, error);
        if (!ReadSmapMetadata(bytes, scene, &refused))
            return NoteUnread(record.Path, refused.Message);
        AddUses(at, AssetsNamedBy(scene));
    }

    void AddUsesOfStaged(AssetIndex at, const AssetStaging& staged)
    {
        if (!staged.Error.empty())
            NoteUnread(staged.Record.Path, staged.Error);
        AddUses(at, staged.Dependencies);
        for (const std::string& source : staged.Sources)
            AddUses(at, { { .Path = source } });
    }

    void AddUses(AssetIndex at, const std::vector<AssetRef>& refs)
    {
        for (const AssetRef& ref : refs)
            if (const std::optional<AssetIndex> used = Find(ref))
                Uses[at].push_back(*used);
    }

    void AddScenesNothingUses()
    {
        std::vector<bool> named(Assets.size(), false);
        for (const std::vector<AssetIndex>& uses : Uses)
            for (const AssetIndex used : uses)
                named[used] = true;
        for (AssetIndex at = 0; at < Assets.size(); ++at)
            if (Assets[at].Entry.Type == AssetType::Scene && !named[at])
                AddLevel({ .Path = Assets[at].Entry.Path });
    }

    // `roots` and all they use, nearest first, but no other level and nothing in `without`.
    std::vector<AssetIndex> WhatTheseUse(const std::vector<AssetIndex>& roots, const std::vector<bool>& without) const
    {
        std::vector<bool> seen = without;
        std::vector<AssetIndex> found;
        const auto add = [&](AssetIndex at) {
            if (seen[at])
                return;
            seen[at] = true;
            found.push_back(at);
        };
        for (const AssetIndex root : roots)
            add(root);
        for (std::size_t next = 0; next < found.size(); ++next)
            for (const AssetIndex used : Uses[found[next]])
                if (!IsLevel[used])
                    add(used);
        return found;
    }

    std::vector<AssetIndex> Take(const std::vector<AssetIndex>& roots)
    {
        std::vector<AssetIndex> run = WhatTheseUse(roots, Taken);
        for (const AssetIndex at : run)
            Taken[at] = true;
        return run;
    }

    std::vector<AssetIndex> TakeWhatNoLevelNeeds()
    {
        std::vector<bool> needed(Assets.size(), false);
        for (const AssetIndex at : WhatTheseUse(Levels, needed))
            needed[at] = true;
        std::vector<AssetIndex> rest;
        for (AssetIndex at = 0; at < Assets.size(); ++at)
            if (!needed[at])
                rest.push_back(at);
        return Take(rest);
    }

    void NoteUnread(const std::string& path, const std::string& why)
    {
        if (Unread++ == 0)
            FirstUnread = std::format("'{}': {}", path, why);
    }

    void ReportUnread() const
    {
        if (Unread > 0)
            Log.Warn("{} assets do not say what they use, so it may be placed far from them; the first is {}", Unread,
                     FirstUnread);
    }

    std::vector<ContentRootAsset> Assets;
    const RuntimeAssets& Mounted;
    Logger& Log;
    std::unordered_map<std::string, AssetIndex> ByPath;
    std::vector<std::vector<AssetIndex>> Uses;
    // In the order they are packaged in.
    std::vector<AssetIndex> Levels;
    std::vector<bool> IsLevel;
    std::vector<bool> Taken;
    std::size_t Unread = 0;
    std::string FirstUnread;
};
}

std::vector<PackagedRun> LayOutPackage(std::vector<ContentRootAsset> assets, const RuntimeAssets& mounted)
{
    return PackageLayout(std::move(assets), mounted).Runs();
}
