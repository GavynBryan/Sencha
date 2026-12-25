#pragma once

#include "CubeDemoScene.h"
#include "FreeCamera.h"

#include <input/InputContextSet.h>

#include <app/Game.h>
#include <components/ActiveCameraService.h>
#include <assets/runtime/AssetPreloader.h>
#include <assets/runtime/RuntimeAssets.h>
#include <audio/SoundPlayer.h>
#include <world/serialization/SceneSerializationContext.h>
#include <world/transform/TransformComponents.h>
#include <zone/AsyncZoneLoader.h>

#include <memory>
#include <optional>

#include <assets/hotreload/SourceReloadRoots.h>

class CubeDemoGame final : public Game
{
public:
    void OnStart(GameStartupContext& ctx) override;
    void OnRegisterSystems(SystemRegisterContext& ctx) override;
    void OnPlatformEvent(PlatformEventContext& ctx) override;
    void OnShutdown(GameShutdownContext& ctx) override;

private:
    RuntimeAssets& RuntimeAssetState();
    const RuntimeAssets& RuntimeAssetState() const;

    bool ZoneActive = false;
    std::optional<RuntimeAssets> Assets;
    std::optional<AssetPreloader> Preloader;
    std::unique_ptr<SoundPlayer> Sounds;
    std::unique_ptr<SceneSerializationContext> SceneContext;
    std::optional<AsyncZoneLoader> ZoneLoader;
    FreeCamera FreeCam;
    // Held for the process: the demo is always in its fly context.
    InputContextLease FlyInput;
    DemoScene Demo;

    std::optional<SourceReloadRoots> Sources;

};
