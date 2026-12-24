#include "project/ContentRootListing.h"

#include <assets/cook/ContentManifestCook.h>
#include <core/assets/AssetRegistry.h>
#include <core/logging/LoggingProvider.h>

#include <utility>

ContentRootListing::ContentRootListing(const AssetRegistry& registry, std::vector<std::filesystem::path> roots,
                                       LoggingProvider& logging)
    : Registry(registry)
    , Roots(std::move(roots))
    , Logging(logging)
    , ListedRevision(registry.Revision())
{
}

void ContentRootListing::Update()
{
    if (Registry.Revision() == ListedRevision)
        return;
    // Taken as listed even when a root fails, which is logged: the next change lists it again.
    ListedRevision = Registry.Revision();
    for (const std::filesystem::path& root : Roots)
        (void)RefreshContentManifest(root, Logging.GetLogger<ContentRootListing>());
}
