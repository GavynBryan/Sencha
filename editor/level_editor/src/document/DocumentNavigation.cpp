#include "DocumentNavigation.h"

#include "cook/BrushCookInput.h"
#include "document/EditorDocument.h"
#include "cook/NavigationCookInput.h"

#include <assets/cook/NavigationCook.h>
#include <assets/cook/StaticCollisionGeometry.h>

DocumentNavigation BuildDocumentNavigation(const EditorDocument& document,
                                           const std::filesystem::path& assetsRoot,
                                           std::span<const NavLinkRecord> worldLinks)
{
    DocumentNavigation result;
    NavigationSettingsLookup settings = FindNavigationSettings(assetsRoot);
    result.Diagnostics = std::move(settings.Diagnostics);
    if (!settings.Settings)
        return result;

    const CookBrushStreams brushes = CollectCookBrushes(document);
    const StaticCollisionGeometry geometry = CollectStaticCollisionGeometry(brushes.CollisionBrushes());
    const std::vector<NavLinkRecord> links = CollectNavLinks(document);
    NavigationCookResult cooked = CookZoneNavigation(NavigationCookInput{
        .Positions = geometry.Positions,
        .Indices = geometry.Indices,
        .Settings = &*settings.Settings,
        .AreaVolumes = {},
        .Links = links,
        .WorldLinks = worldLinks,
    });
    result.Diagnostics.insert(result.Diagnostics.end(), cooked.Diagnostics.begin(),
                              cooked.Diagnostics.end());
    if (!cooked.HasErrors())
        result.File = std::move(cooked.Navigation);
    return result;
}
