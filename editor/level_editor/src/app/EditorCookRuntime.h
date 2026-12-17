#pragma once

#include "project/CookSession.h"
#include "project/PieDriver.h"
#include "project/PlayLoop.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class ConsoleRegistry;
class Engine;
class SceneRenderQueueBuilder;
class WorldDocument;
struct ProjectDescriptor;
struct RuntimeAssets;

// Cooking, and the play that cooks and then launches. They are one group because
// the preview and a play both follow what a cook publishes.
class EditorCookRuntime
{
public:
    EditorCookRuntime(Engine& engine, WorldDocument& world, ProjectDescriptor* project, RuntimeAssets* assets);

    void RegisterConsoleCommands(ConsoleRegistry& registry, std::string_view commandOwner);

    // Runs before a cook or a play session reads the disk; false stops it.
    void SetSaveGate(std::function<bool(std::string& error)> gate);

    // Once per frame: notes what is open for Play, and refreshes the baked
    // lighting preview when one is showing and a cook has published since.
    void Update(SceneRenderQueueBuilder* previewBuilder);

    // Loads the focus document's published cook into the preview immediately,
    // for the moment the user switches the preview on rather than waiting for
    // the next cook.
    void RefreshPreviewNow(SceneRenderQueueBuilder& previewBuilder);
    // Whether the focus document has a cook for the compiled view to show.
    [[nodiscard]] bool HasCompiledView() { return Session.FocusPublication().has_value(); }

    // Starts the selected profile. `rebuild` forces a full cook rather than
    // reusing cached steps.
    void Start(bool rebuild = false);
    void Cancel();
    // Saves, cooks what the level can load with the selected profile, and
    // launches it when the cook is done.
    void Play() { (void)Loop.Play(PlayTopology::Alone, SelectedProfile); }
    [[nodiscard]] bool IsActive() const { return Session.IsActive(); }

    [[nodiscard]] const CookSession::Record* LastRecord() const { return Session.LastRecord(); }
    [[nodiscard]] CookSession& GetSession() { return Session; }
    [[nodiscard]] PieDriver& Player() { return Driver; }
    [[nodiscard]] const PlayLoop& GetPlayLoop() const { return Loop; }

    [[nodiscard]] const std::string& SelectedProfileId() const { return SelectedProfile; }
    void SelectProfile(std::string id) { SelectedProfile = std::move(id); }

    // The panel listing profiles, so the toolbar's profile menu and the panel
    // agree on the selection. Non-owning; the UI feature owns the panel.

private:
    std::function<bool(std::string& error)> Save;
    CookSession Session;
    PieDriver   Driver;
    PlayLoop    Loop;

    std::string        SelectedProfile = "full";
    std::uint64_t      PreviewSerial = 0;
    std::optional<CookSession::Publication> PreviewShown; // what the preview last loaded
};
