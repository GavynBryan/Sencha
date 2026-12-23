#include "CubeDemoGame.h"

#include <app/Application.h>
#include <core/config/EngineConfig.h>
#include <platform/UserPaths.h>

int main(int argc, char** argv)
{
    Application app(argc, argv);
    app.Configure([](EngineConfig& config) {
        config.App.Name = "Sencha Cube Demo";
        config.Window.Title = "Sencha Cube Demo";
        config.Window.Width = 1280;
        config.Window.Height = 720;
        config.Window.GraphicsApi = WindowGraphicsApi::Vulkan;
        // Sfx bus for scene AudioSourceComponents (docs/audio/runtime.md):
        // looping ambients belong on a Reject bus with voice headroom so a
        // steal never silences them.
        EngineAudioBusConfig sfx;
        sfx.Name = "Sfx";
        sfx.MaxVoices = 8;
        sfx.StealPolicy = VoiceStealPolicy::Reject;
        sfx.Rings = true;
        config.Audio.Buses.push_back(std::move(sfx));
        // A desktop application: its settings persist under the user's
        // configuration directory, in a file named for it.
        config.Console.SettingsRoot = (UserConfigDirectory() / "sencha").string();
    });

    return app.Run<CubeDemoGame>();
}
