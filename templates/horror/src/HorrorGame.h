#pragma once

#include <app/Game.h>
#include <core/console/ConsoleTypes.h>

#include "HorrorSessionPolicy.h"

#include <string_view>

class PawnKit;

// The game module: what this game registers with the engine, what it puts on
// the console, and how it answers the two questions the participant lifecycle
// asks. Everything the run has loaded, and everything it took to load it,
// belongs to HorrorSessionPolicy.
class HorrorGame final : public Game
{
public:
    void OnConfigure(GameConfigureContext& ctx) override;
    void OnRegisterVocabulary(World& world) override;
    void OnStart(GameStartupContext& ctx) override;
    void OnRegisterSystems(SystemRegisterContext& ctx) override;

private:
    // Services this game made, which the engine owns and closes.
    HorrorSessionPolicy* Session = nullptr;
    PawnKit* Pawns = nullptr;
};
