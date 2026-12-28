#pragma once

#include <core/assets/AssetCatalog.h>
#include <core/assets/AssetRecord.h>
#include <core/assets/AssetRef.h>

#include <any>
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

//=============================================================================
// The staged-load contract (docs/assets/pipeline.md, Decision C)
//
// Every asset type splits its load into two halves, mirroring the
// AsyncZoneLoader build/finalize split:
//
//   LoadStaged  -- file IO + decode into plain CPU data. Pure with respect
//                  to engine state (no caches, no services, no Vulkan), so
//                  it may run on a task thread. Errors return in
//                  AssetStaging::Error; the stage half does not log.
//   CommitTyped -- owner thread only. Inserts into the cache, performs the
//                  GPU upload, returns the handle. Logs its own failures.
//
// Only the staging half is virtual. It is the half the async driver runs
// without knowing the asset type, against a loader it resolved from a type
// tag. A commit is always issued against a loader the caller already names,
// and each loader's CommitTyped returns that loader's own handle type, so
// routing it through a type-erased virtual would only lose the handle.
//
// The synchronous path is LoadStaged + CommitTyped called back-to-back on
// the owner thread -- one code path, two schedulings, which is what makes
// every loader testable deterministically with zero threads.
//
// Chunking is the loader's duty: v1 is one commit per asset; a payload
// that would blow the drain budget must be reshaped as multiple staged
// tasks when a profile demands it, not split by the committer.
//=============================================================================

struct AssetStaging
{
    AssetRecord Record;

    // Loader-defined CPU payload (MeshGeometry, Image, MaterialDescription,
    // ...). Type-erased so heterogeneous loads can flow through one driver;
    // each loader's commit knows its own payload type and rejects others.
    std::any Payload;

    // Assets this payload's commit resolves through the front door and must
    // therefore find resident: a material's textures, a skinned mesh's
    // skeleton. Declared by the stage half because that is where the payload
    // is parsed; the async driver reads them and orders commits accordingly.
    // A commit that inline-loads instead of declaring is the double-release
    // hazard this exists to remove.
    std::vector<AssetRef> Dependencies;

    // Of Dependencies, those this commits without when they do not load.
    std::vector<AssetRef> OptionalDependencies;

    // Other assets this was read from, by path, also when staging failed on one: all
    // it `extends` and `includes`, and an optional dependency it went without, with
    // what that was read from. A change to one loads this again.
    std::vector<std::string> Sources;

    // The catalog the stage found the record and Sources in. Null for a load that
    // commits at once, where nothing can change in between.
    std::shared_ptr<const AssetCatalog> Catalog;

    // Non-empty means staging failed. Set instead of logging because the
    // stage half may run off the owner thread; the committer/driver logs.
    std::string Error;

    [[nodiscard]] bool IsValid() const { return Error.empty() && Payload.has_value(); }

    // Record's bytes. False when they cannot be read, which Error then says.
    [[nodiscard]] bool ReadBytes(std::vector<std::byte>& out);

    // After the dependency declared as that did not load. `mendedBy` is every path a change to which could make it load
    // (AssetSystem::WhatCouldMend). False, and nothing changed, unless it is optional.
    [[nodiscard]] bool GoWithout(const AssetRef& declared, std::vector<std::string> mendedBy);
};

class IAssetStager
{
public:
    virtual ~IAssetStager() = default;

    // Task-thread half. The record carries its own bytes; `catalog` is every
    // asset there was when the owner asked for the stage. A loader whose content
    // names no other asset ignores it.
    [[nodiscard]] virtual AssetStaging LoadStaged(const AssetRecord& record,
                                                  const AssetCatalog& catalog) = 0;
};
