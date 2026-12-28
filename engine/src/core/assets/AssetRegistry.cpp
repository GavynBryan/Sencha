#include <core/assets/AssetRegistry.h>

#include <core/assets/LooseFile.h>

#include <algorithm>
#include <filesystem>
#include <utility>

namespace
{
    // Two records made from one file hold different content objects, so the file and its hash decide.
    bool DescribeTheSameContent(const AssetRecord& a, const AssetRecord& b)
    {
        const std::filesystem::path file = LooseFileOf(a);
        const bool sameFile = a.ContentHash != 0 && !file.empty() && file == LooseFileOf(b);
        const bool sameBytes = a.Content == b.Content || sameFile;
        return sameBytes && a.ContentHash == b.ContentHash && a.SourceKind == b.SourceKind && a.Data == b.Data;
    }

    std::filesystem::path AsAbsolute(const std::filesystem::path& root)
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

std::optional<ContentMountId> AssetRegistry::AddMount(const std::filesystem::path& root)
{
    const std::filesystem::path wanted = AsAbsolute(root);
    const auto known = std::find(MountRoots.begin() + 1, MountRoots.end(), wanted);
    const ContentMountId mount{ static_cast<std::uint32_t>(known - MountRoots.begin()) };
    if (known != MountRoots.end())
        return mount;
    if (mount.Value > kMaxContentMounts)
        return std::nullopt;
    MountRoots.push_back(wanted);
    return mount;
}

ContentMountId AssetRegistry::MountHolding(const std::filesystem::path& file) const
{
    const std::filesystem::path wanted = AsAbsolute(file);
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
    else if (record.Mount.Value >= MountRoots.size())
        Log.Warn("rejected '{}' from mount {}, which does not exist", record.Path, record.Mount.Value);
    else
        return true;
    return false;
}

void AssetRegistry::MoveToOverriddenPath(AssetRecord& record) const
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
    MoveToOverriddenPath(placed);
    if (FindInMount(placed.Path, placed.Mount) != nullptr)
    {
        Log.Warn("asset path '{}' is already registered; rejected", placed.Path);
        return false;
    }
    return Place(std::move(placed));
}

bool AssetRegistry::RegisterOrUpdate(const AssetRecord& record)
{
    if (!IsRegistrable(record))
        return false;

    AssetRecord placed = record;
    MoveToOverriddenPath(placed);
    AssetRecord* held = HeldBy(placed.Path, placed.Mount);
    if (held == nullptr)
        return Place(std::move(placed));
    if (held->Type != placed.Type)
    {
        Log.Warn("'{}' is registered as a {}; rejected as a {}", placed.Path, AssetTypeToString(held->Type),
            AssetTypeToString(placed.Type));
        return false;
    }
    if (!DescribeTheSameContent(*held, placed))
    {
        held->SourceKind = placed.SourceKind;
        held->Content = std::move(placed.Content);
        held->ContentHash = placed.ContentHash;
        held->Data = std::move(placed.Data);
        Changed();
    }
    return !placed.Id.IsValid() || AssignIdFromMount(placed.Path, placed.Id, placed.Mount);
}

bool AssetRegistry::RegisterListed(AssetRecord record)
{
    if (!IsRegistrable(record))
        return false;
    if (!record.Id.IsValid())
        record.Id = AssetIdOfPath(record.Path);
    Catalog.OnlyListedPaths.insert_or_assign(record.Id, record.Path);
    const std::string path = record.Path;
    Catalog.OnlyListed.insert_or_assign(path, std::move(record));
    Changed();
    return true;
}

bool AssetRegistry::Place(AssetRecord record)
{
    record.StatedId = record.Id;
    if (const auto held = Catalog.RecordsByPath.find(record.Path); held != Catalog.RecordsByPath.end())
        return PlaceAmongHolders(held->second, std::move(record));

    // As if the package it is listed from were mounted, so that an asset goes by one id wherever it is known.
    if (const auto listed = Catalog.OnlyListed.find(record.Path);
        listed != Catalog.OnlyListed.end() && listed->second.Mount < record.Mount)
        record.Id = listed->second.Id;
    if (!ChooseId(record))
        return false;
    const std::string path = record.Path;
    const AssetRecord& placed = Catalog.RecordsByPath.emplace(path, std::move(record)).first->second;
    Catalog.RecordsById.emplace(placed.Id, &placed);
    Changed();
    Log.Debug("registered {} '{}'", AssetTypeToString(placed.Type), path);
    return true;
}

// `read` is assigned over and never moved in the map, so what is keyed by its id
// goes on pointing at it.
bool AssetRegistry::PlaceAmongHolders(AssetRecord& read, AssetRecord record)
{
    if (read.Type != record.Type)
    {
        Log.Error("'{}' is a {} in one mount and a {} in another; the later registered is rejected",
            record.Path, AssetTypeToString(read.Type), AssetTypeToString(record.Type));
        return false;
    }

    if (EarliestHolder(read).Mount < record.Mount)
        record.Id = read.Id;
    else if (!ChooseId(record))
        return false;
    const AssetId id = record.Id;

    std::vector<AssetRecord>& beneath = Catalog.Replaced[record.Path];
    if (record.Mount > read.Mount)
    {
        Log.Debug("'{}' is replaced by a later mount", record.Path);
        beneath.push_back(std::exchange(read, std::move(record)));
    }
    else
    {
        const auto at = std::ranges::upper_bound(beneath, record.Mount, {}, &AssetRecord::Mount);
        beneath.insert(at, std::move(record));
    }
    Changed();
    return BindId(read, id);
}

bool AssetRegistry::Unregister(std::string_view path)
{
    const AssetRecord* held = FindByPath(path);
    return held != nullptr && Unregister(path, held->Mount);
}

bool AssetRegistry::Unregister(std::string_view path, ContentMountId mount)
{
    const auto it = Catalog.RecordsByPath.find(std::string(path));
    if (it == Catalog.RecordsByPath.end())
        return false;

    AssetRecord& read = it->second;
    const auto replaced = Catalog.Replaced.find(it->first);
    if (replaced == Catalog.Replaced.end())
    {
        if (read.Mount != mount)
            return false;
        Catalog.RecordsById.erase(read.Id);
        Catalog.FormerIds.insert_or_assign(it->first, read.Id);
        Catalog.RecordsByPath.erase(it);
        Changed();
        return true;
    }

    std::vector<AssetRecord>& beneath = replaced->second;
    const bool decidedTheId = beneath.front().Mount == mount;
    if (read.Mount == mount)
    {
        read = std::move(beneath.back());
        beneath.pop_back();
    }
    else if (std::erase_if(beneath, [mount](const AssetRecord& record) { return record.Mount == mount; }) == 0)
    {
        return false;
    }
    if (beneath.empty())
        Catalog.Replaced.erase(replaced);
    Changed();

    if (decidedTheId)
    {
        AssetRecord earliest = EarliestHolder(read);
        earliest.Id = earliest.StatedId;
        if (ChooseId(earliest))
            (void)BindId(read, earliest.Id);
    }
    return true;
}

bool AssetRegistry::AssignId(std::string_view path, AssetId id)
{
    const AssetRecord* read = FindByPath(path);
    if (read == nullptr)
    {
        Log.Warn("cannot assign id to unregistered path '{}'", path);
        return false;
    }
    return AssignIdFromMount(path, id, EarliestHolder(*read).Mount);
}

bool AssetRegistry::AssignIdFromMount(std::string_view path, AssetId id, ContentMountId mount)
{
    if (!id.IsValid())
    {
        Log.Warn("rejected invalid id for '{}'", path);
        return false;
    }

    const auto it = Catalog.RecordsByPath.find(std::string(path));
    if (it == Catalog.RecordsByPath.end())
        return false;
    AssetRecord& read = it->second;
    if (EarliestHolder(read).Mount == mount && !BindId(read, id))
        return false;

    if (read.Mount == mount)
    {
        read.StatedId = id;
        return true;
    }
    const auto replaced = Catalog.Replaced.find(it->first);
    if (replaced == Catalog.Replaced.end())
        return false;
    const auto holder = std::ranges::find(replaced->second, mount, &AssetRecord::Mount);
    if (holder == replaced->second.end())
        return false;
    holder->StatedId = id;
    return true;
}

bool AssetRegistry::BindId(AssetRecord& read, AssetId id)
{
    if (const auto bound = Catalog.RecordsById.find(id); bound != Catalog.RecordsById.end() && bound->second != &read)
    {
        Log.Warn("id {} is already bound to '{}'; rejected for '{}'",
            AssetIdToString(id), bound->second->Path, read.Path);
        return false;
    }

    const AssetId before = std::exchange(read.Id, id);
    if (const auto replaced = Catalog.Replaced.find(read.Path); replaced != Catalog.Replaced.end())
        for (AssetRecord& record : replaced->second)
            record.Id = id;
    if (before == id)
        return true;
    Catalog.RecordsById.erase(before);
    Catalog.RecordsById.emplace(id, &read);
    Changed();
    return true;
}

bool AssetRegistry::ChooseId(AssetRecord& record)
{
    const AssetId wanted = record.Id.IsValid() ? record.Id : AssetIdOfPath(record.Path);
    const AssetRecord* holder = FindById(wanted);
    if (holder != nullptr && holder->Path == record.Path)
    {
        record.Id = wanted;
        return true;
    }
    if (holder != nullptr && EarliestHolder(*holder).Mount != record.Mount)
    {
        Log.Error("'{}' may not go by id {}, which is '{}' in another mount",
            record.Path, AssetIdToString(wanted), holder->Path);
        return false;
    }

    record.Id = wanted;
    for (uint64_t salt = 1; Catalog.RecordsById.contains(record.Id); ++salt)
        record.Id = AssetIdOfPath(record.Path, salt);
    if (holder != nullptr)
        Log.Warn("'{}' states id {}, which '{}' already holds; it goes by {}", record.Path,
            AssetIdToString(wanted), holder->Path, AssetIdToString(record.Id));
    return true;
}

const AssetRecord& AssetRegistry::EarliestHolder(const AssetRecord& read) const
{
    const auto replaced = Catalog.Replaced.find(read.Path);
    return replaced != Catalog.Replaced.end() ? replaced->second.front() : read;
}

const AssetRecord* AssetRegistry::FindInMount(std::string_view path, ContentMountId mount) const
{
    for (const AssetRecord* record : HoldersOf(path))
        if (record->Mount == mount)
            return record;
    return nullptr;
}

AssetRecord* AssetRegistry::HeldBy(std::string_view path, ContentMountId mount)
{
    return const_cast<AssetRecord*>(FindInMount(path, mount));
}

void AssetRegistry::Changed()
{
    Snapshot.reset();
    ++Revision_;
}

std::shared_ptr<const AssetCatalog> AssetRegistry::CatalogSnapshot() const
{
    if (Snapshot == nullptr)
        Snapshot = std::make_shared<const AssetCatalog>(Catalog);
    return Snapshot;
}

void AssetRegistry::NoteContentChanged(std::string_view path)
{
    const auto it = Catalog.RecordsByPath.find(std::string(path));
    if (it == Catalog.RecordsByPath.end())
        return;
    ++it->second.ContentRevision;
    Snapshot.reset();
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
