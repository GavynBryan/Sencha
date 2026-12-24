#pragma once

#include <assets/ui/UiPackageCache.h>
#include <assets/ui/UiPackageFormat.h>
#include <core/assets/AssetFormat.h>
#include <core/assets/AssetStager.h>
#include <core/logging/Logger.h>

class LoggingProvider;

//=============================================================================
// UiPackageAssetLoader
//
// Staged load for cooked UI packages. Stage: bytes -> UiPackage, declaring the
// package's resource table as the staging's dependencies. Commit: register with
// UiPackageCache. Payload type: UiPackage.
//
// Declaring dependencies is the whole reason this kind needs no machinery of
// its own: the preloader already resolves AssetStaging::Dependencies, holds
// them until the dependent commits, and detects cycles. A package's fonts and
// textures are warm before a document built from it opens, and the open screen
// takes its own leases against those warm caches.
//
//=============================================================================
class UiPackageAssetLoader final : public IAssetStager
{
public:
    static constexpr AssetFormatRange kReads = AssetFormatRange::Only(kSuiVersion);

    UiPackageAssetLoader(LoggingProvider& logging, UiPackageCache* cache);

    [[nodiscard]] AssetStaging LoadStaged(const AssetRecord& record,
                                          const AssetCatalog& catalog) override;

    [[nodiscard]] UiPackageHandle CommitTyped(AssetStaging&& staged);

    // Hot reload: swaps the cached package in place. Whether an open document
    // rebuilds is the runtime's decision, not this one -- a screen has state
    // worth carrying across and this layer knows nothing about it.
    [[nodiscard]] bool CommitReload(AssetStaging&& staged);

private:
    Logger& Log;
    UiPackageCache* Cache = nullptr;
};
