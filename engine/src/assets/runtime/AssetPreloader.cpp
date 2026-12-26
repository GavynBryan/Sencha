#include <assets/runtime/AssetPreloader.h>

#include <world/scene/SmapFormat.h>

#include <assets/runtime/AssetSystem.h>
#include <core/assets/AssetKindRegistry.h>
#include <core/logging/LoggingProvider.h>
#include <jobs/AsyncTaskQueue.h>

#include <algorithm>
#include <format>
#include <iterator>
#include <utility>

namespace
{
// Of an asset that `path` declares as a `wanted`, which the registry does not have as one.
std::string WhyUnusable(const std::string& path, const AssetRef& declared, AssetType wanted, const AssetRecord* found)
{
    if (found == nullptr)
        return std::format("'{}' declares '{}', which is in no mounted content root", path, declared.Path);
    return std::format("'{}' declares '{}' as a {} asset, but it is a {}", path, declared.Path,
                       AssetTypeToString(wanted), AssetTypeToString(found->Type));
}
} // namespace

// -- AssetPreload ---------------------------------------------------------------

void AssetPreload::SetOnComplete(std::function<void()> callback)
{
    if (Cancelled || !callback)
        return;

    if (IsComplete())
    {
        callback();
        return;
    }

    OnComplete = std::move(callback);
}

void AssetPreload::ReleaseAll()
{
    HeldAssets.clear();
}

void AssetPreload::Cancel()
{
    Cancelled = true;
    OnComplete = nullptr;
    ReleaseAll();
}

void AssetPreload::AddPending()
{
    ++Pending;
}

void AssetPreload::FinishOne(bool failed)
{
    if (failed)
        ++Failures;

    if (Pending > 0)
        --Pending;
}

void AssetPreload::Store(AssetLease lease)
{
    // A cancelled preload lets the lease die here, which releases the
    // reference the commit took.
    if (!Cancelled && lease.IsValid())
        HeldAssets.push_back(std::move(lease));
}

void AssetPreload::FireOnComplete()
{
    if (Cancelled || !OnComplete)
        return;

    auto callback = std::move(OnComplete);
    OnComplete = nullptr;
    callback();
}

// -- AssetPreloader ---------------------------------------------------------------

AssetPreloader::AssetPreloader(LoggingProvider& logging,
                               AssetRegistry& registry,
                               AssetSystem& assets,
                               AsyncTaskQueue& tasks)
    : Log(logging.GetLogger<AssetPreloader>())
    , Registry(registry)
    , Assets(assets)
    , Tasks(tasks)
{
}

bool AssetPreloader::CanStage(const AssetRecord& record) const
{
    const AssetKindRegistration* kind = Assets.Kinds().Find(record.Type);
    // Only File records have bytes to stage; a procedural asset exists only
    // because something registered it directly.
    return kind != nullptr && kind->IsLoadable()
        && record.SourceKind == AssetSourceKind::File;
}

std::shared_ptr<AssetPreload> AssetPreloader::BeginSceneDependencies(std::span<const SmapDependency> dependencies)
{
    return Begin(ResolveSmapDependencyPaths(dependencies, Registry));
}

std::shared_ptr<AssetPreload> AssetPreloader::Begin(std::span<const std::string> paths)
{
    std::shared_ptr<AssetPreload> preload(new AssetPreload());

    for (const std::string& path : paths)
    {
        const AssetRecord* record = Registry.FindByPath(path);
        if (record == nullptr)
        {
            Log.Warn("'{}' has no registry record; sync fallback will report it",
                     path);
            ++preload->Failures;
            continue;
        }

        // A kind this process cannot hold is not a preload failure: a manifest
        // describes the content, not the process reading it, and a dedicated
        // host that cannot commit a mesh should not read its bytes to throw
        // them away.
        if (!Assets.HasStore(record->Type))
            continue;

        if (AssetLease resident = Assets.TryAcquireLease(record->Path, record->Type))
        {
            preload->Store(std::move(resident));
            continue;
        }

        if (!CanStage(*record))
        {
            Log.Warn("'{}' ({}, {}) cannot be staged; "
                     "sync fallback will report it",
                     path, AssetTypeToString(record->Type),
                     AssetSourceKindToString(record->SourceKind));
            ++preload->Failures;
            continue;
        }

        preload->AddPending();
        RequestLoad(*record, LoadWaiter{ .Preload = preload });
    }

    return preload;
}

void AssetPreloader::RequestLoad(const AssetRecord& record, LoadWaiter waiter)
{
    if (AssetLease resident = Assets.TryAcquireLease(record.Path, record.Type))
    {
        if (waiter.IsDependency())
        {
            OnDependencyFinished(waiter.ParentPath, record.Path, std::move(resident), /*failed*/ false);
        }
        else if (waiter.Preload)
        {
            waiter.Preload->Store(std::move(resident));
            waiter.Preload->FinishOne(/*failed*/ false);
        }
        return;
    }

    if (!CanStage(record))
    {
        Deliver(waiter, record.Type, record.Path, /*failed*/ true);
        return;
    }

    if (InFlight.Begin(record.Path, std::move(waiter))
        == AssetInFlightTable<LoadWaiter>::BeginResult::Started)
    {
        SubmitStagedLoad(record);
    }
}

void AssetPreloader::SubmitStagedLoad(const AssetRecord& record)
{
    Assets.StageAsync(record, Tasks, [this, type = record.Type, path = record.Path](AssetStaging staging) {
        OnAssetStaged(type, path, std::move(staging));
    });
}

void AssetPreloader::OnAssetStaged(AssetType type,
                                   const std::string& path,
                                   AssetStaging&& staging)
{
    if (!staging.IsValid())
    {
        FailLoad(type, path, std::move(staging.Error), std::move(staging.Sources));
        return;
    }

    std::vector<AssetRecord> toLoad;
    std::vector<AssetLease> residentDependencies;
    std::vector<std::string> edges;
    std::unordered_set<std::string> unique;

    for (const AssetRef& declared : std::vector(staging.Dependencies))
    {
        if (declared.Path.empty() && !declared.Id.IsValid())
            continue;

        // As the registry knows it, exactly as the synchronous load takes it: where
        // the asset is now, which a reference by id may not have said, and its type
        // when the compile could not say (a verb binding's asset, before any verb
        // gives its kind).
        const AssetRef current = Registry.Current(declared);
        const AssetRecord* record = Registry.Find(current);
        if (record == nullptr || record->Type != current.Type)
        {
            const std::string reason = WhyUnusable(path, declared, current.Type, record);
            if (!TakeStandInOrGoWithout(staging, declared, reason, residentDependencies))
            {
                std::ranges::move(Assets.WhatCouldMend(current.Path), std::back_inserter(staging.Sources));
                FailLoad(type, path, reason, std::move(staging.Sources));
                return;
            }
            continue;
        }
        // Gone without, as Begin goes without a manifest's.
        if (!Assets.HasStore(record->Type))
            continue;
        const AssetRef dependency{ current.Type, record->Path, record->Id };
        if (!unique.insert(dependency.Path).second)
            continue;

        // Checked before the edge is recorded: a cycle would otherwise leave
        // both payloads waiting on each other forever.
        if (dependency.Path == path || WouldCreateCycle(path, dependency.Path))
        {
            FailLoad(type, path, std::format("dependency cycle between '{}' and '{}'", path, dependency.Path),
                     std::move(staging.Sources));
            return;
        }

        edges.push_back(dependency.Path);

        if (AssetLease resident = Assets.TryAcquireLease(dependency.Path, dependency.Type))
            residentDependencies.push_back(std::move(resident));
        else
            toLoad.push_back(*record);
    }

    DependencyEdges[path] = std::move(edges);

    PendingCommit pending;
    pending.Type = type;
    pending.Staging = std::move(staging);
    pending.DependencyLeases = std::move(residentDependencies);
    pending.PendingDependencies = static_cast<uint32_t>(toLoad.size());
    PendingCommits.emplace(path, std::move(pending));

    if (toLoad.empty())
    {
        CommitReady(path);
        return;
    }

    for (const AssetRecord& dependency : toLoad)
        RequestLoad(dependency, LoadWaiter{ .ParentPath = path });
}

bool AssetPreloader::GoWithout(AssetStaging& staging, const std::string& path) const
{
    const auto declared = std::ranges::find_if(
        staging.Dependencies, [&](const AssetRef& reference) { return Registry.Current(reference).Path == path; });
    return declared != staging.Dependencies.end() && staging.GoWithout(*declared, Assets.WhatCouldMend(path));
}

bool AssetPreloader::TakeStandInOrGoWithout(AssetStaging& staging, const AssetRef& declared, const std::string& reason,
                                            std::vector<AssetLease>& standIns)
{
    const AssetRef current = Registry.Current(declared);
    AssetLease standIn = Assets.FailLoad(declared.Path, current.Type, reason);
    if (!standIn.IsValid())
        return staging.GoWithout(declared, Assets.WhatCouldMend(current.Path));
    standIns.push_back(std::move(standIn));
    return true;
}

void AssetPreloader::OnDependencyFinished(const std::string& parentPath,
                                          const std::string& path,
                                          AssetLease dependency,
                                          bool failed)
{
    auto it = PendingCommits.find(parentPath);
    if (it == PendingCommits.end())
        return;

    PendingCommit& pending = it->second;
    if (!failed && dependency.IsValid())
        pending.DependencyLeases.push_back(std::move(dependency));
    else if (!GoWithout(pending.Staging, path))
    {
        pending.DependencyFailed = true;
        std::ranges::move(Assets.WhatCouldMend(path), std::back_inserter(pending.Staging.Sources));
    }

    if (pending.PendingDependencies > 0)
        --pending.PendingDependencies;

    if (pending.PendingDependencies != 0)
        return;

    if (const AssetRecord* changed = Assets.RecordToRestage(pending.Staging))
    {
        PendingCommits.erase(it);
        DependencyEdges.erase(parentPath);
        SubmitStagedLoad(*changed);
        return;
    }

    if (pending.DependencyFailed)
    {
        FailLoad(pending.Type, parentPath, std::format("a dependency of '{}' did not load", parentPath),
                 std::move(pending.Staging.Sources));
        return;
    }

    CommitReady(parentPath);
}

void AssetPreloader::CommitReady(const std::string& path)
{
    auto it = PendingCommits.find(path);
    if (it == PendingCommits.end())
        return;

    // Moved out before the commit runs: the commit resolves refs through the
    // front door and must not find this entry mid-flight.
    PendingCommit pending = std::move(it->second);
    PendingCommits.erase(it);
    DependencyEdges.erase(path);

    std::vector<std::string> sources = pending.Staging.Sources;
    const AssetCommitOutcome created = Assets.Commit(std::move(pending.Staging));
    // The dependency leases outlive the commit that needed them and release
    // here; the committed asset holds its own references by now.
    if (!created.IsValid())
    {
        FailLoad(pending.Type, path, AssetSystem::CommitFailureReason(path, created), std::move(sources));
        return;
    }
    CompleteLoad(pending.Type, path, /*failed*/ false);
}

void AssetPreloader::FailLoad(AssetType type, const std::string& path, std::string reason,
                              std::vector<std::string> sources)
{
    // Held across the deliveries, so each waiter's reference is taken while
    // the stand-in is still there to take.
    const AssetLease standIn = Assets.FailLoad(path, type, std::move(reason), std::move(sources));
    CompleteLoad(type, path, /*failed*/ !standIn.IsValid());
}

void AssetPreloader::CompleteLoad(AssetType type, const std::string& path, bool failed)
{
    PendingCommits.erase(path);
    DependencyEdges.erase(path);

    ++DeliveryDepth;
    for (const LoadWaiter& waiter : InFlight.Finish(path))
        Deliver(waiter, type, path, failed);
    --DeliveryDepth;

    // Outermost delivery only: a dependency chain unwinds through nested
    // CompleteLoad calls, and a completion callback must not run while that
    // bookkeeping is still on the stack.
    if (DeliveryDepth != 0)
        return;

    std::vector<std::shared_ptr<AssetPreload>> finished = std::move(FinishedThisDrain);
    FinishedThisDrain.clear();
    for (const std::shared_ptr<AssetPreload>& preload : finished)
        preload->FireOnComplete();
}

void AssetPreloader::Deliver(const LoadWaiter& waiter,
                             AssetType type,
                             const std::string& path,
                             bool failed)
{
    AssetLease lease;
    if (!failed)
        lease = Assets.TryAcquireLease(path, type);

    const bool deliveryFailed = failed || !lease.IsValid();

    if (waiter.IsDependency())
    {
        OnDependencyFinished(waiter.ParentPath, path, std::move(lease), deliveryFailed);
        return;
    }

    if (!waiter.Preload)
        return;

    waiter.Preload->Store(std::move(lease));
    waiter.Preload->FinishOne(deliveryFailed);
    if (waiter.Preload->IsComplete())
        FinishedThisDrain.push_back(waiter.Preload);
}

bool AssetPreloader::WouldCreateCycle(std::string_view parent,
                                      std::string_view dependency) const
{
    std::unordered_set<std::string> visited;
    return Reaches(dependency, parent, visited);
}

bool AssetPreloader::Reaches(std::string_view from,
                             std::string_view target,
                             std::unordered_set<std::string>& visited) const
{
    if (from == target)
        return true;

    const std::string key(from);
    if (!visited.insert(key).second)
        return false;

    auto it = DependencyEdges.find(key);
    if (it == DependencyEdges.end())
        return false;

    for (const std::string& dependency : it->second)
    {
        if (Reaches(dependency, target, visited))
            return true;
    }

    return false;
}

std::vector<AssetLease> LoadSceneDependencies(AssetSystem& assets, std::span<const SmapDependency> dependencies)
{
    std::vector<AssetLease> loaded;
    for (const SmapDependency& dependency : dependencies)
        if (AssetLease lease = assets.LoadNamed({ .Path = dependency.Path, .Id = dependency.Id }); lease.IsValid())
            loaded.push_back(std::move(lease));
    return loaded;
}
