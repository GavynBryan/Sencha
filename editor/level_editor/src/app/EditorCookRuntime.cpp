#include "EditorCookRuntime.h"

#include "render/SceneRenderQueueBuilder.h"

#include <app/Engine.h>
#include <core/console/ConsoleRegistry.h>
#include <core/console/ConsoleService.h>

#include <utility>

EditorCookRuntime::EditorCookRuntime(Engine& engine, WorldDocument& world, ProjectDescriptor* project,
                                     RuntimeAssets* assets)
    : Session(engine.Logging(), engine.Console().Registry(), engine.Tasks(), world, project, assets)
    , Driver(engine, project)
    , Loop(engine.Logging(), Session, world, project,
           { .Save = [this](std::string& error) { return !Save || Save(error); },
             .CanLaunch = [this](std::string& error) { return Driver.CanLaunch(error); },
             .Launch = [this](const PlayTarget& target, PlayTopology topology, std::string& error) {
                 return Driver.Launch(target, topology, error);
             } })
{
}

void EditorCookRuntime::SetSaveGate(std::function<bool(std::string& error)> gate)
{
    Save = gate;
    Session.SetSaveGate(std::move(gate));
}

void EditorCookRuntime::RegisterConsoleCommands(ConsoleRegistry& registry, std::string_view commandOwner)
{
    Session.RegisterCommands(registry, commandOwner);
    Driver.RegisterCommands(registry, commandOwner);
    Loop.RegisterCommands(registry, commandOwner, [this] { return SelectedProfile; });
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
    Loop.Update();

    // A newer cook, or a focus on another level, refreshes an enabled
    // compiled view in place.
    if (previewBuilder == nullptr || !previewBuilder->LightmapPreviewEnabled())
        return;
    if (Session.PublicationSerial() != PreviewSerial || Session.FocusPublication() != PreviewShown)
        RefreshPreviewNow(*previewBuilder);
}
