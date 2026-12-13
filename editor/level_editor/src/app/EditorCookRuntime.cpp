#include "EditorCookRuntime.h"

#include "render/SceneRenderQueueBuilder.h"

#include <core/console/ConsoleRegistry.h>

EditorCookRuntime::EditorCookRuntime(Engine& engine, WorldDocument& world, ProjectDescriptor* project,
                                     RuntimeAssets* assets)
    : Session(engine, world, project, assets)
    , Driver(engine, world, project, assets)
{
}

void EditorCookRuntime::RegisterConsoleCommands(ConsoleRegistry& registry, std::string_view commandOwner)
{
    Session.RegisterCommands(registry, commandOwner);
    Driver.RegisterCommands(registry, commandOwner);
}

void EditorCookRuntime::Start(bool rebuild)
{
    (void)Session.StartById(SelectedProfile, rebuild);
}

void EditorCookRuntime::Cancel()
{
    Session.Cancel();
}

void EditorCookRuntime::RefreshPreviewNow(SceneRenderQueueBuilder& previewBuilder)
{
    const std::optional<CookSession::Publication>& published = Session.FocusPublication();
    if (published)
        previewBuilder.SetLightmapPreview({ .CookedScenePath = published->Scene,
                                            .ContentRoot = published->ContentRoot,
                                            .CookedThisSession = published->ThisSession });
    else
        previewBuilder.ClearLightmapPreview();
    PreviewShown = published;
    PreviewSerial = Session.PublicationSerial();
}

void EditorCookRuntime::Update(SceneRenderQueueBuilder* previewBuilder)
{
    if (Session.PublicationSerial() != AppliedSerial)
    {
        AppliedSerial = Session.PublicationSerial();
        if (!Session.LastCookedWorld().empty())
            Driver.UseCookedWorld(Session.LastCookedWorld(), Session.LastCookedZone());
        else if (const CookSession::Record* record = Session.LastRecord())
            Driver.UseCookedLevel(record->Map);
    }

    // A newer cook, or a focus on another level, refreshes an enabled
    // compiled view in place.
    if (previewBuilder == nullptr || !previewBuilder->LightmapPreviewEnabled())
        return;
    if (Session.PublicationSerial() != PreviewSerial || Session.FocusPublication() != PreviewShown)
        RefreshPreviewNow(*previewBuilder);
}
