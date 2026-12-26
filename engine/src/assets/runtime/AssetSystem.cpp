#include <assets/runtime/AssetSystem.h>

#include <core/logging/LoggingProvider.h>
#include <jobs/AsyncTaskQueue.h>

#include <algorithm>
#include <cassert>
#include <format>
#include <iterator>
#include <utility>
#include <vector>

namespace
{
    bool ReadsTheSame(const AssetRecord* before, const AssetRecord* now)
    {
        if (before == nullptr || now == nullptr)
            return before == now;
        return before->Content == now->Content && before->ContentRevision == now->ContentRevision;
    }
}

AssetSystem::AssetSystem(LoggingProvider& logging, AssetRegistry& registry)
    : Log(logging.GetLogger<AssetSystem>())
    , Registry(registry)
{
}

IAssetStore* AssetSystem::StoreFor(AssetType type, AssetArity arity)
{
    AssetKindRegistration* kind = KindRegistry.Find(type);
    if (kind == nullptr)
        return nullptr;
    return arity == AssetArity::List ? kind->ListStore : kind->Store;
}

const IAssetStore* AssetSystem::StoreFor(AssetType type, AssetArity arity) const
{
    const AssetKindRegistration* kind = KindRegistry.Find(type);
    if (kind == nullptr)
        return nullptr;
    return arity == AssetArity::List ? kind->ListStore : kind->Store;
}

IAssetListStore* AssetSystem::ListStoreFor(AssetType type)
{
    AssetKindRegistration* kind = KindRegistry.Find(type);
    return kind ? kind->ListStore : nullptr;
}

bool AssetSystem::HasStore(AssetType type) const
{
    return StoreFor(type) != nullptr;
}

AssetStoreTable AssetSystem::Stores() const
{
    AssetStoreTable stores;
    for (const AssetKindRegistration& kind : KindRegistry.Entries())
    {
        if (kind.Store != nullptr)
            stores.Add(kind.Type, AssetArity::Single, *kind.Store);
        if (kind.ListStore != nullptr)
            stores.Add(kind.Type, AssetArity::List, *kind.ListStore);
    }
    return stores;
}

AssetLease AssetSystem::TryAcquireLease(std::string_view path, AssetType type)
{
    IAssetStore* store = StoreFor(type);
    return store ? store->TryAcquireLease(path) : AssetLease{};
}

AssetLease AssetSystem::LoadLease(std::string_view path, AssetType type)
{
    if (path.empty())
    {
        Log.Error("empty asset path");
        return {};
    }

    // Finds a moved asset by its old path too: a document read before the move names that.
    const AssetRecord* record = Registry.Find(AssetRef{ .Path = std::string(path) });
    if (record == nullptr)
    {
        // A stand-in already waits here with its reason recorded; asking
        // again is not a new failure.
        if (AssetLease standIn = TryAcquireLease(path, type); standIn.IsValid())
            return standIn;
        return FailLoad(path, type, std::format("'{}' is in no mounted content root", path));
    }
    if (record->Type != type)
        return FailLoad(path, type, std::format("'{}' is a {} asset, not a {}", record->Path,
                                                AssetTypeToString(record->Type), AssetTypeToString(type)));

    if (AssetLease resident = TryAcquireLease(record->Path, type); resident.IsValid())
        return resident;

    const std::string recordPath = record->Path;

    // A procedural asset is put into its store by whoever built it; there are
    // no bytes to stage, and a stand-in under its path would take its place.
    if (record->SourceKind == AssetSourceKind::Procedural)
    {
        std::string reason = std::format("no runtime resource registered for procedural {} '{}'",
                                         AssetTypeToString(type), recordPath);
        Log.Error("{}", reason);
        RecordFailure(recordPath, type, std::move(reason));
        return {};
    }

    IAssetStager* stager = LoaderFor(type);
    if (stager == nullptr)
        return FailLoad(recordPath, type, std::format("no loader registered for {} '{}'", AssetTypeToString(type),
                                                      recordPath));

    AssetStaging staged = stager->LoadStaged(*record, *Registry.CatalogSnapshot());
    if (!staged.IsValid())
        return FailLoad(recordPath, type, std::move(staged.Error), std::move(staged.Sources));

    std::vector<std::string> sources = staged.Sources;
    AssetCommitOutcome committed = Commit(std::move(staged));
    if (committed.IsValid())
        return std::move(committed.Handle);
    if (!committed.FailedDependency.empty())
        std::ranges::move(WhatCouldMend(committed.FailedDependency), std::back_inserter(sources));
    return FailLoad(recordPath, type, CommitFailureReason(recordPath, committed), std::move(sources));
}

AssetLease AssetSystem::LoadNamed(const AssetRef& named)
{
    const AssetRecord* record = Registry.Find(named);
    return record != nullptr && HasStore(record->Type) ? LoadLease(record->Path, record->Type) : AssetLease{};
}

std::string AssetSystem::CommitFailureReason(std::string_view path, const AssetCommitOutcome& outcome)
{
    if (!outcome.Error.empty())
        return std::format("'{}': {}", path, outcome.Error);
    if (outcome.FailedDependency.empty())
        return std::format("'{}' was staged but could not be committed", path);
    if (outcome.FailedDependency == path)
        return std::format("'{}' is part of a dependency cycle", path);
    return std::format("'{}' depends on '{}', which did not load", path, outcome.FailedDependency);
}

AssetLease AssetSystem::FailLoad(std::string_view path, AssetType type, std::string reason,
                                 std::vector<std::string> sources)
{
    Log.Error("{}", reason);
    RecordFailure(path, type, std::move(reason), std::move(sources));

    const AssetKindRegistration* kind = KindRegistry.Find(type);
    if (kind == nullptr || !kind->StandIn)
        return {};
    if (AssetLease standIn = TryAcquireLease(path, type); standIn.IsValid())
        return standIn;
    return kind->StandIn(path);
}

std::vector<std::string> AssetSystem::WhatCouldMend(std::string_view path) const
{
    std::vector<std::string> paths{ std::string(path) };
    for (const LoadFailure& failure : Failures)
        if (failure.Path == path)
            std::ranges::copy(failure.Sources, std::back_inserter(paths));
    return paths;
}

void AssetSystem::RetryStandIns(AsyncTaskQueue& tasks)
{
    if (Registry.Revision() == RetriedAtRevision)
        return;
    RetriedAtRevision = Registry.Revision();

    // A copy: a retry that loads clears its own entry.
    const std::vector<LoadFailure> failures = Failures;
    for (const LoadFailure& failure : failures)
        RetryStandIn(failure, tasks);
}

void AssetSystem::RetryStandIn(const LoadFailure& failure, AsyncTaskQueue& tasks)
{
    if (!IsResident(failure.Path, failure.Type))
        return;
    const AssetRecord* record = Registry.FindByPath(failure.Path);
    if (record == nullptr || record->Type != failure.Type || record->SourceKind != AssetSourceKind::File)
        return;
    StageReload(*record, tasks);
}

void AssetSystem::StageReload(const AssetRecord& record, AsyncTaskQueue& tasks)
{
    if (LoaderFor(record.Type) == nullptr)
        return;
    StageAsync(record, tasks, [this](AssetStaging staged) {
        const std::string path = staged.Record.Path;
        const AssetType type = staged.Record.Type;
        if (Reload(std::move(staged)))
            Log.Info("reloaded {} '{}'", AssetTypeToString(type), path);
    });
}

void AssetSystem::StageAsync(const AssetRecord& record, AsyncTaskQueue& tasks,
                             std::function<void(AssetStaging)> commit)
{
    IAssetStager* stager = LoaderFor(record.Type);
    assert(stager != nullptr && "AssetSystem::StageAsync: the kind has no loader");
    tasks.Submit<AssetStaging>(
        [stager, record, catalog = Registry.CatalogSnapshot()]() -> AssetStaging {
            AssetStaging staged = stager->LoadStaged(record, *catalog);
            staged.Catalog = catalog;
            return staged;
        },
        [this, &tasks, commit = std::move(commit)](AssetStaging staged) {
            if (const AssetRecord* changed = RecordToRestage(staged))
                StageAsync(*changed, tasks, commit);
            else
                commit(std::move(staged));
        });
}

const AssetRecord* AssetSystem::RecordToRestage(const AssetStaging& staged) const
{
    const AssetRecord* record = Registry.FindByPath(staged.Record.Path);
    if (staged.Catalog == nullptr || record == nullptr)
        return nullptr;
    const auto changed = [&](const std::string& path) {
        const AssetRef asset{ .Path = path };
        return !ReadsTheSame(staged.Catalog->Find(asset), Registry.Find(asset));
    };
    return changed(record->Path) || std::ranges::any_of(staged.Sources, changed) ? record : nullptr;
}

void AssetSystem::RecordFailure(std::string_view path, AssetType type, std::string reason,
                                std::vector<std::string> sources)
{
    const auto found = std::ranges::find_if(Failures, [&](const LoadFailure& failure) {
        return failure.Path == path && failure.Type == type;
    });
    if (found != Failures.end())
    {
        found->Sources = std::move(sources);
        if (found->Reason == reason)
            return;
        found->Reason = std::move(reason);
    }
    else
    {
        Failures.push_back({ std::string(path), std::move(reason), type, std::move(sources) });
    }
    ++FailuresVersion;
}

void AssetSystem::ClearFailure(std::string_view path, AssetType type)
{
    if (std::erase_if(Failures, [&](const LoadFailure& failure) { return failure.Path == path && failure.Type == type; })
        > 0)
        ++FailuresVersion;
}

std::string_view AssetSystem::GetPathForLease(AssetType type,
                                              std::uint64_t token) const
{
    const IAssetStore* store = StoreFor(type);
    return store != nullptr ? store->GetPath(token) : std::string_view{};
}

void AssetSystem::ReleaseLease(AssetType type, std::uint64_t token, AssetArity arity)
{
    if (IAssetStore* store = StoreFor(type, arity); store != nullptr)
        store->ReleaseToken(token);
}

AssetLease AssetSystem::InternList(AssetType type, std::span<const std::uint64_t> members)
{
    IAssetListStore* store = ListStoreFor(type);
    if (store == nullptr)
    {
        Log.Error("no list store registered for {}", AssetTypeToString(type));
        return {};
    }
    return store->InternList(members);
}

std::vector<std::uint64_t> AssetSystem::ListMembers(AssetType type, std::uint64_t token) const
{
    const AssetKindRegistration* kind = KindRegistry.Find(type);
    if (kind == nullptr || kind->ListStore == nullptr)
        return {};
    return kind->ListStore->ListMembers(token);
}

AssetCommitOutcome AssetSystem::Commit(AssetStaging&& staged)
{
    const AssetKindRegistration* kind = KindRegistry.Find(staged.Record.Type);
    if (kind == nullptr || !kind->Commit)
    {
        Log.Error("no commit registered for {} '{}'",
                  AssetTypeToString(staged.Record.Type), staged.Record.Path);
        return {};
    }

    const std::string path = staged.Record.Path;
    const AssetType type = staged.Record.Type;
    AssetCommitOutcome committed = kind->Commit(std::move(staged));
    if (committed.IsValid())
        ClearFailure(path, type);
    return committed;
}

bool AssetSystem::Reload(AssetStaging&& staged)
{
    const std::string path = staged.Record.Path;
    const AssetType type = staged.Record.Type;
    if (!staged.IsValid())
    {
        Log.Error("reload of '{}' failed: {}", path, staged.Error);
        RecordFailure(path, type, std::move(staged.Error), std::move(staged.Sources));
        return false;
    }

    const AssetKindRegistration* kind = KindRegistry.Find(type);
    if (kind == nullptr || !kind->Reload)
    {
        Log.Error("no reload registered for {} '{}'", AssetTypeToString(type), path);
        return false;
    }

    AssetReloadOutcome reloaded = kind->Reload(std::move(staged));
    if (!reloaded)
    {
        if (!reloaded.Error.empty())
        {
            std::string reason = std::format("'{}': {}", path, reloaded.Error);
            Log.Error("reload failed: {}", reason);
            RecordFailure(path, type, std::move(reason));
        }
        return false;
    }
    ClearFailure(path, type);
    ++Reloads;
    return true;
}

AssetId AssetSystem::IdOf(const AssetRef& reference, AssetType expectedType) const
{
    if (reference.Id.IsValid() || reference.Path.empty())
        return reference.Id;
    const AssetRecord* record = Resolve(reference.Path, expectedType);
    return record != nullptr ? record->Id : AssetId{};
}

const AssetRecord* AssetSystem::Resolve(std::string_view path, AssetType expectedType) const
{
    if (path.empty())
        return nullptr;
    // Finds a moved asset by its old path too: a document read before the move names that.
    const AssetRecord* record = Registry.Find(AssetRef{ .Path = std::string(path) });
    return record != nullptr && record->Type == expectedType ? record : nullptr;
}

bool AssetSystem::IsResident(std::string_view path, AssetType type) const
{
    const IAssetStore* store = StoreFor(type);
    return store != nullptr && store->IsResident(path);
}

std::string_view AssetSystem::ResolveRefPath(AssetId id,
                                             std::string_view fallbackPath,
                                             AssetType expectedType) const
{
    if (!id.IsValid())
        return fallbackPath;

    const AssetRecord* record = Registry.FindById(id);
    if (record == nullptr)
        return fallbackPath;

    if (record->Type != expectedType)
    {
        Log.Error("id {} is a {} asset, expected {}; falling back to path '{}'",
                  AssetIdToString(id),
                  AssetTypeToString(record->Type),
                  AssetTypeToString(expectedType),
                  fallbackPath);
        return fallbackPath;
    }

    return record->Path;
}

IAssetStager* AssetSystem::LoaderFor(AssetType type)
{
    AssetKindRegistration* kind = KindRegistry.Find(type);
    return kind ? kind->Stager : nullptr;
}
