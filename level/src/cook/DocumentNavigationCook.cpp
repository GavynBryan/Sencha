#include "DocumentNavigationCook.h"

#include "CookArtifactPaths.h"
#include "CookProfile.h"
#include "CookStepProgress.h"
#include "DocumentCookContext.h"
#include "DocumentCookOutput.h"

#include <assets/cook/NavigationCook.h>
#include <navigation/NavigationFile.h>

#include <algorithm>
#include <string>

namespace
{
    CookDiagnostic MissingSettingsWarning()
    {
        return CookDiagnostic{
            .Severity = CookDiagnosticSeverity::Warning,
            .Source = CookDiagnosticSource::NavigationSettings,
            .Rule = "nav.settings.missing",
            .Message = "navigation links exist but the project has no navigation.settings "
                       "asset; no navigation was cooked",
        };
    }
}

bool CookDocumentNavigation(const DocumentCookContext& ctx,
                            const DocumentCookSnapshot& snapshot,
                            const StaticCollisionGeometry& geometry,
                            std::optional<CookedArtifact>& navigationArtifact)
{
    DocumentCookResult& result = ctx.Result;
    ctx.Progress.Begin(CookStepIds::Navigation);
    const auto fail = [&result](std::string message)
    {
        result.Error = "CookDocument: " + std::move(message);
        return false;
    };

    std::vector<CookDiagnostic>& diagnostics = result.Diagnostics;
    diagnostics.insert(diagnostics.end(), snapshot.NavigationDiagnostics.begin(),
                       snapshot.NavigationDiagnostics.end());
    if (HasCookErrors(diagnostics))
        return fail("navigation settings are invalid");

    if (snapshot.Navigation.has_value())
    {
        const NavigationCookResult cooked = CookZoneNavigation(NavigationCookInput{
            .Positions = geometry.Positions,
            .Indices = geometry.Indices,
            .Settings = &*snapshot.Navigation,
            .AreaVolumes = {},
            .Links = snapshot.NavLinks,
            .WorldLinks = snapshot.WorldLinkNavLinks,
        });
        diagnostics.insert(diagnostics.end(), cooked.Diagnostics.begin(), cooked.Diagnostics.end());
        result.NavigationTileCount = cooked.TileCount;
        result.NavigationPolygonCount = cooked.PolygonCount;
        if (cooked.HasErrors())
            return fail("navigation cook reported errors");
        if (cooked.Navigation)
        {
            navigationArtifact = StageArtifact(ctx, AssetType::Navigation, kNavigationFile,
                                               EncodeNavigationFile(*cooked.Navigation));
            if (!navigationArtifact)
                return false;
        }
    }
    else if (!snapshot.NavLinks.empty())
    {
        diagnostics.push_back(MissingSettingsWarning());
    }
    ctx.Progress.Complete();
    return true;
}
