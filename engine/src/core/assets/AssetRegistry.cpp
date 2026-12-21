#include <core/assets/AssetRegistry.h>

#include <core/assets/AssetKindRegistry.h>

#include <core/assets/AssetIdentity.h>
#include <core/assets/LooseFile.h>
#include <core/hash/ContentHash.h>
#include <core/json/JsonParser.h>
#include <core/json/JsonValue.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <utility>

namespace
{
    std::string MakeVirtualAssetPath(const std::filesystem::path& root,
                                     const std::filesystem::path& file)
    {
        std::filesystem::path relative = std::filesystem::relative(file, root);
        return AssetPathOf(relative.generic_string());
    }

    bool AreEquivalentRecords(const AssetRecord& a, const AssetRecord& b)
    {
        return a.Type == b.Type
            && a.SourceKind == b.SourceKind
            && a.Path == b.Path
            && a.ContentHash == b.ContentHash
            && a.Version == b.Version;
    }

    std::filesystem::path AsMountRoot(const std::filesystem::path& root)
    {
        std::error_code ec;
        std::filesystem::path full = std::filesystem::absolute(root, ec).lexically_normal();
        return full.has_filename() ? full : full.parent_path();
    }

    bool IsWithin(const std::filesystem::path& file, const std::filesystem::path& root)
    {
        return std::mismatch(root.begin(), root.end(), file.begin(), file.end()).first == root.end();
    }
}

AssetRegistry::AssetRegistry(LoggingProvider& logging)
    : Log(logging.GetLogger<AssetRegistry>())
{
}

ContentMountId AssetRegistry::AddMount(const std::filesystem::path& root)
{
    const std::filesystem::path wanted = AsMountRoot(root);
    const auto known = std::find(MountRoots.begin() + 1, MountRoots.end(), wanted);
    if (known == MountRoots.end())
    {
        MountRoots.push_back(wanted);
        return ContentMountId{ static_cast<std::uint32_t>(MountRoots.size() - 1) };
    }
    return ContentMountId{ static_cast<std::uint32_t>(known - MountRoots.begin()) };
}

ContentMountId AssetRegistry::MountHolding(const std::filesystem::path& file) const
{
    const std::filesystem::path wanted = AsMountRoot(file);
    std::size_t holding = 0;
    for (std::size_t i = 1; i < MountRoots.size(); ++i)
        if (IsWithin(wanted, MountRoots[i])
            && (holding == 0 || IsWithin(MountRoots[i], MountRoots[holding])))
            holding = i;
    return ContentMountId{ static_cast<std::uint32_t>(holding) };
}

bool AssetRegistry::IsRegistrable(const AssetRecord& record) const
{
    if (record.Path.empty())
        Log.Warn("rejected asset record with empty path");
    else if (!IsValidAssetPath(record.Path))
        Log.Warn("rejected invalid asset path '{}'", record.Path);
    else if (record.Type == AssetType::Unknown)
        Log.Warn("rejected '{}' with unknown asset type", record.Path);
    else if (record.SourceKind == AssetSourceKind::Unknown)
        Log.Warn("rejected '{}' with unknown asset source kind", record.Path);
    else
        return true;
    return false;
}

void AssetRegistry::FollowOverride(AssetRecord& record) const
{
    const AssetRecord* target = record.Overrides.IsValid() ? FindById(record.Overrides) : nullptr;
    if (target != nullptr && EarliestHolder(*target).Mount < record.Mount)
        record.Path = target->Path;
}

bool AssetRegistry::Register(const AssetRecord& record)
{
    if (!IsRegistrable(record))
        return false;

    AssetRecord placed = record;
    FollowOverride(placed);
    if (const AssetRecord* held = FindInMount(placed.Path, placed.Mount); held != nullptr)
    {
        Log.Warn("{} asset path '{}' rejected",
            AreEquivalentRecords(*held, placed) ? "duplicate" : "conflicting", placed.Path);
        return false;
    }
    return Place(std::move(placed));
}

bool AssetRegistry::RegisterOrVerify(const AssetRecord& record)
{
    if (!IsRegistrable(record))
        return false;

    AssetRecord placed = record;
    FollowOverride(placed);
    const AssetRecord* held = FindInMount(placed.Path, placed.Mount);
    if (held == nullptr)
        return Place(std::move(placed));
    if (!AreEquivalentRecords(*held, placed))
    {
        Log.Warn("conflicting asset path '{}' rejected", placed.Path);
        return false;
    }
    return !placed.Id.IsValid() || AssignId(placed.Path, placed.Id, placed.Mount);
}

bool AssetRegistry::Place(AssetRecord record)
{
    if (const auto held = RecordsByPath.find(record.Path); held != RecordsByPath.end())
        return PlaceOverHeld(held->second, std::move(record));

    if (!ChooseId(record))
        return false;
    const std::string path = record.Path;
    const AssetRecord& placed = RecordsByPath.emplace(path, std::move(record)).first->second;
    RecordsById.emplace(placed.Id, &placed);
    Changed();
    Log.Debug("registered {} '{}'", AssetTypeToString(placed.Type), path);
    return true;
}

// `held` is assigned over and never moved in the map, so what is keyed by its id
// goes on pointing at it.
bool AssetRegistry::PlaceOverHeld(AssetRecord& held, AssetRecord record)
{
    if (held.Type != record.Type)
    {
        Log.Error("'{}' is a {} in one mount and a {} in another; the later registered is rejected",
            record.Path, AssetTypeToString(held.Type), AssetTypeToString(record.Type));
        return false;
    }

    record.Id = held.Id;
    std::vector<AssetRecord>& beneath = Replaced[record.Path];
    if (record.Mount > held.Mount)
    {
        Log.Debug("'{}' is replaced by a later mount", record.Path);
        beneath.push_back(std::exchange(held, std::move(record)));
    }
    else
    {
        const auto at = std::ranges::upper_bound(beneath, record.Mount, {}, &AssetRecord::Mount);
        beneath.insert(at, std::move(record));
    }
    Changed();
    return true;
}

bool AssetRegistry::Unregister(std::string_view path)
{
    const AssetRecord* held = FindByPath(path);
    return held != nullptr && Unregister(path, held->Mount);
}

bool AssetRegistry::Unregister(std::string_view path, ContentMountId mount)
{
    const auto it = RecordsByPath.find(std::string(path));
    if (it == RecordsByPath.end())
        return false;

    const auto replaced = Replaced.find(it->first);
    if (replaced == Replaced.end())
    {
        if (it->second.Mount != mount)
            return false;
        RecordsById.erase(it->second.Id);
        FormerIds.insert_or_assign(it->first, it->second.Id);
        RecordsByPath.erase(it);
        Changed();
        return true;
    }

    std::vector<AssetRecord>& beneath = replaced->second;
    if (it->second.Mount == mount)
    {
        it->second = std::move(beneath.back());
        beneath.pop_back();
    }
    else if (std::erase_if(beneath, [mount](const AssetRecord& record) { return record.Mount == mount; }) == 0)
    {
        return false;
    }
    if (beneath.empty())
        Replaced.erase(replaced);
    Changed();
    return true;
}

bool AssetRegistry::AssignId(std::string_view path, AssetId id)
{
    if (!id.IsValid())
    {
        Log.Warn("rejected invalid id for '{}'", path);
        return false;
    }

    auto it = RecordsByPath.find(std::string(path));
    if (it == RecordsByPath.end())
    {
        Log.Warn("cannot assign id to unregistered path '{}'", path);
        return false;
    }

    if (it->second.Id == id)
        return true;

    if (auto bound = RecordsById.find(id); bound != RecordsById.end())
    {
        Log.Warn("id {} is already bound to '{}'; rejected for '{}'",
            AssetIdToString(id), bound->second->Path, path);
        return false;
    }

    RecordsById.erase(it->second.Id);
    it->second.Id = id;
    if (const auto replaced = Replaced.find(it->first); replaced != Replaced.end())
        for (AssetRecord& record : replaced->second)
            record.Id = id;
    RecordsById.emplace(id, &it->second);
    Changed();
    return true;
}

bool AssetRegistry::AssignId(std::string_view path, AssetId id, ContentMountId mount)
{
    const AssetRecord* held = FindByPath(path);
    if (held != nullptr && EarliestHolder(*held).Mount < mount)
        return true;
    return AssignId(path, id);
}

bool AssetRegistry::ChooseId(AssetRecord& record)
{
    const AssetId wanted = record.Id.IsValid() ? record.Id : AssetIdOfPath(record.Path);
    const AssetRecord* holder = FindById(wanted);
    if (holder != nullptr && EarliestHolder(*holder).Mount != record.Mount)
    {
        Log.Error("'{}' goes by id {}, which is '{}' in another mount; it is rejected",
            record.Path, AssetIdToString(wanted), holder->Path);
        return false;
    }

    record.Id = wanted;
    for (uint64_t salt = 1; RecordsById.contains(record.Id); ++salt)
        record.Id = AssetIdOfPath(record.Path, salt);
    if (holder != nullptr)
        Log.Warn("'{}' states id {}, which '{}' already holds; it goes by {}", record.Path,
            AssetIdToString(wanted), holder->Path, AssetIdToString(record.Id));
    return true;
}

const AssetRecord& AssetRegistry::EarliestHolder(const AssetRecord& held) const
{
    const auto replaced = Replaced.find(held.Path);
    return replaced != Replaced.end() ? replaced->second.front() : held;
}

const AssetRecord* AssetRegistry::FindInMount(std::string_view path, ContentMountId mount) const
{
    for (const AssetRecord* record : HoldersOf(path))
        if (record->Mount == mount)
            return record;
    return nullptr;
}

std::vector<const AssetRecord*> AssetRegistry::HoldersOf(std::string_view path) const
{
    std::vector<const AssetRecord*> holders;
    if (const AssetRecord* held = FindByPath(path); held != nullptr)
        holders.push_back(held);
    if (const auto replaced = Replaced.find(std::string(path)); replaced != Replaced.end())
        for (auto record = replaced->second.rbegin(); record != replaced->second.rend(); ++record)
            holders.push_back(&*record);
    return holders;
}

void AssetRegistry::Changed()
{
    PathsSnapshot.reset();
    ++Revision_;
}

const AssetRecord* AssetRegistry::FindByPath(std::string_view path) const
{
    auto it = RecordsByPath.find(std::string(path));
    return it == RecordsByPath.end() ? nullptr : &it->second;
}

const AssetRecord* AssetRegistry::FindById(AssetId id) const
{
    auto it = RecordsById.find(id);
    return it == RecordsById.end() ? nullptr : it->second;
}

const AssetRecord* AssetRegistry::Find(const AssetRef& ref) const
{
    if (const AssetRecord* byId = ref.Id.IsValid() ? FindById(ref.Id) : nullptr)
        return byId;
    if (ref.Path.empty())
        return nullptr;
    if (const AssetRecord* byPath = FindByPath(ref.Path))
        return byPath;
    const auto former = FormerIds.find(ref.Path);
    return former != FormerIds.end() ? FindById(former->second) : nullptr;
}

std::shared_ptr<const AssetPathsById> AssetRegistry::PathsById() const
{
    if (PathsSnapshot == nullptr)
    {
        auto paths = std::make_shared<AssetPathsById>();
        paths->reserve(RecordsById.size());
        for (const auto& [id, record] : RecordsById)
            paths->emplace(id, record->Path);
        PathsSnapshot = std::move(paths);
    }
    return PathsSnapshot;
}

AssetRef AssetRegistry::Current(AssetRef ref) const
{
    if (const AssetRecord* found = Find(ref))
    {
        ref.Path = found->Path;
        ref.Id = found->Id;
        if (ref.Type == AssetType::Unknown)
            ref.Type = found->Type;
    }
    return ref;
}

bool AssetRegistry::Contains(std::string_view path) const
{
    return FindByPath(path) != nullptr;
}

bool IsHiddenContentFolder(const std::filesystem::path& folder)
{
    return folder.filename().string().starts_with('.');
}

namespace
{
    // A file as the registry records it: its kind's type by extension, the id it
    // states, its bytes' hash (zero when they cannot be read).
    std::optional<AssetRecord> DescribeAssetFile(std::string assetPath,
                                                 const std::filesystem::path& file,
                                                 const AssetKindRegistry& kinds)
    {
        const AssetType type = kinds.FindTypeByExtension(file.extension().generic_string());
        if (type == AssetType::Unknown)
            return std::nullopt;
        AssetRecord record;
        record.Type = type;
        record.SourceKind = AssetSourceKind::File;
        record.Path = std::move(assetPath);
        record.Content = LooseFile(file);
        record.Id = ReadStatedAssetId(file).value_or(AssetId{});
        if (!HashFileContents(file.generic_string(), record.ContentHash))
            record.ContentHash = 0;
        return record;
    }
}

bool RegisterAssetFile(std::string_view assetPath,
                       const std::filesystem::path& file,
                       AssetRegistry& registry,
                       const AssetKindRegistry& kinds)
{
    std::optional<AssetRecord> record = DescribeAssetFile(std::string(assetPath), file, kinds);
    if (!record.has_value())
        return false;
    record->Mount = registry.MountHolding(file);
    return registry.RegisterOrVerify(*record);
}

bool ScanAssetsDirectory(std::string_view rootDirectory,
                         AssetRegistry& registry,
                         const AssetKindRegistry& kinds)
{
    if (rootDirectory.empty())
    {
        registry.Log.Warn("cannot scan empty asset root");
        return false;
    }

    const std::filesystem::path root{std::string(rootDirectory)};
    std::error_code ec;
    if (!std::filesystem::is_directory(root, ec))
    {
        registry.Log.Warn("asset root '{}' is not a directory", root.generic_string());
        return false;
    }

    const ContentMountId mount = registry.MountHolding(root);
    bool ok = true;
    std::size_t registered = 0;
    for (std::filesystem::recursive_directory_iterator it(root, ec), end; it != end; it.increment(ec))
    {
        if (ec)
        {
            registry.Log.Warn("asset scan skipped entry under '{}': {}",
                root.generic_string(), ec.message());
            ok = false;
            ec.clear();
            continue;
        }

        if (!it->is_regular_file(ec))
        {
            // Never descend into the cooked cache: its artifacts carry
            // virtual paths assigned at cook time, not derived from their
            // physical location (docs/assets/pipeline.md, Decision B).
            if (IsHiddenContentFolder(it->path()))
                it.disable_recursion_pending();
            continue;
        }

        // Source formats (.png, .gltf, ...) match no registered kind: they reach
        // the registry through import-on-demand, registered under their virtual
        // path against the cooked artifact (Decision B).
        std::optional<AssetRecord> record =
            DescribeAssetFile(MakeVirtualAssetPath(root, it->path()), it->path(), kinds);
        if (!record.has_value())
            continue;
        record->Mount = mount;
        if (record->ContentHash == 0)
        {
            registry.Log.Warn("could not hash '{}'; registered with no content hash",
                it->path().generic_string());
            ok = false;
        }
        const bool inserted = registry.Register(*record);
        if (inserted)
            ++registered;
        ok = inserted && ok;
    }

    registry.Log.Info("scanned '{}' ({} asset records{})",
        root.generic_string(),
        registered,
        ok ? "" : ", with errors");
    return ok;
}

int RegisterCookedAssets(std::string_view assetsRoot, AssetRegistry& registry)
{
    const std::filesystem::path indexPath =
        std::filesystem::path(std::string(assetsRoot)) / kCookedCacheDirName / "index.json";

    std::ifstream file(indexPath);
    if (!file.is_open())
        return 0; // no cooked index: physical scan still covers loose runtime files

    std::ostringstream buffer;
    buffer << file.rdbuf();
    const std::optional<JsonValue> json = JsonParse(buffer.str());
    if (!json || !json->IsObject())
        return 0;

    const JsonValue* sources = json->Find("sources");
    if (sources == nullptr || !sources->IsArray())
        return 0;

    const std::filesystem::path root{ std::string(assetsRoot) };
    const ContentMountId mount = registry.MountHolding(root);
    int registered = 0;
    for (const JsonValue& source : sources->AsArray())
    {
        const JsonValue* artifacts = source.IsObject() ? source.Find("artifacts") : nullptr;
        if (artifacts == nullptr || !artifacts->IsArray())
            continue;

        for (const JsonValue& artifact : artifacts->AsArray())
        {
            if (!artifact.IsObject())
                continue;
            const JsonValue* path = artifact.Find("path");
            const JsonValue* fileRel = artifact.Find("file");
            const JsonValue* typeName = artifact.Find("type");
            if (path == nullptr || !path->IsString() || fileRel == nullptr || !fileRel->IsString()
                || typeName == nullptr || !typeName->IsString())
                continue;

            // The physical scan already keyed cooked runtime files (.smesh, ...)
            // by location; this only needs to add the ones it cannot key, and
            // give every one the id its source states.
            const AssetId id = StatedAssetId(artifact).value_or(AssetId{});
            if (registry.FindInMount(path->AsString(), mount) != nullptr)
            {
                if (id.IsValid())
                    (void)registry.AssignId(path->AsString(), id, mount);
                continue;
            }

            AssetType type = AssetType::Unknown;
            if (!AssetTypeFromString(typeName->AsString(), type))
                continue;

            AssetRecord record;
            record.Type = type;
            record.SourceKind = AssetSourceKind::File;
            record.Path = path->AsString();
            record.Id = id;
            record.Mount = mount;
            record.Content = LooseFile(root / fileRel->AsString());
            if (registry.Register(record))
                ++registered;
        }
    }

    return registered;
}
