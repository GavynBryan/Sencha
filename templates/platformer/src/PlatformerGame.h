#pragma once

#include <app/Game.h>
#include <core/console/ConsoleTypes.h>

#include "PlatformerSessionPolicy.h"

#include <string_view>

class ParticipantBodySpawns;

// The game module: what this game registers with the engine, what it puts on
// the console, and how it answers the two questions the participant lifecycle
// asks. Everything the run has loaded, and everything it took to load it,
// belongs to PlatformerSessionPolicy.
class PlatformerGame final : public Game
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

private:
    // Services this game made, which the engine owns and closes.
    PlatformerSessionPolicy* Session = nullptr;
    ParticipantBodySpawns* Bodies = nullptr;
};
