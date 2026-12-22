#pragma once

#include <authored/AuthoredAnnotations.h>

#include <string>

// The arena's own authored choice: which cooked scene the turret command
// places. Empty uses the built-in turret. Which prefab a player's body is
// belongs to the pawn kit (data/pawn.sdata).
struct SENCHA_DATA_TYPE("game.settings", 2)
       SENCHA_LABEL("Game settings")
       SENCHA_DESCRIPTION("Which prefab the turret command places.")
CompiledArenaSettings
{
    SENCHA_FIELD("turret") SENCHA_LABEL("Turret")
    SENCHA_TOOLTIP("Cooked scene placed by the turret command. Empty uses the built-in turret.")
    SENCHA_ASSET(Scene) SENCHA_OPTIONAL
    std::string TurretScenePath; // asset://...smap, or empty
};

#if !defined(SENCHA_CODEGEN)
#  include <src/ArenaSettings.sencha.h>
#endif
