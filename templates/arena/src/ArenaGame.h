#pragma once

#include <app/Game.h>
#include <core/console/ConsoleTypes.h>

#include "ArenaSessionPolicy.h"

#include <assets/data/DataAssetHandle.h>

#include <string_view>

class ArenaScoreOperation;
class ParticipantBodySpawns;

// The game module: what this game registers with the engine, what it puts on
// the console, and how it answers the two questions the participant lifecycle
// asks. Everything the run has loaded, and everything it took to load it,
// belongs to ArenaSessionPolicy.
class ArenaGame final : public Game
{
public:
    void OnConfigure(GameConfigureContext& ctx) override;
    void OnRegisterComponents(ComponentRegistrar& registrar) override;
    void OnRegisterDataAssetTypes(DataAssetTypeRegistry& types,
                                  DataSchemaRegistry& schemas) override;
    void OnUnregisterDataAssetTypes(DataAssetTypeRegistry& types,
                                    DataSchemaRegistry& schemas) override;
    void OnStart(GameStartupContext& ctx) override;
    void OnRegisterSystems(SystemRegisterContext& ctx) override;
    void OnShutdown(GameShutdownContext& ctx) override;
    void OnRegisterVocabulary(World& world) override;

private:
    void InstallScore(Engine& engine);

    // Services this game made, which the engine owns and closes.
    ArenaSessionPolicy* Session = nullptr;
    ParticipantBodySpawns* Bodies = nullptr;
    ArenaScoreOperation* Score = nullptr;
    DataAssetCacheHandle ShellBindingsAsset;
};
