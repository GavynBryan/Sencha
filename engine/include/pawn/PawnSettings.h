#pragma once

#include <authored/AuthoredAnnotations.h>

#include <string>
#include <string_view>

inline constexpr std::string_view kPawnSettingsType = "pawn.settings";
inline constexpr std::string_view kPawnSettingsAsset = "asset://data/pawn.sdata";

// Which prefab the pawn kit spawns as a player's body. Empty means no body: a
// game with no pawn content is a game that is not set up yet, and says so.
struct SENCHA_DATA_TYPE("pawn.settings", 1)
       SENCHA_LABEL("Pawn settings")
       SENCHA_DESCRIPTION("Which prefab a player's body is.")
PawnSettings
{
    SENCHA_FIELD("player_pawn") SENCHA_LABEL("Player pawn")
    SENCHA_TOOLTIP("Cooked scene spawned as a participant's body.") SENCHA_ASSET(Scene) SENCHA_OPTIONAL
    std::string PlayerPawn; // asset://...smap, or empty
};

#if !defined(SENCHA_CODEGEN)
#  include <pawn/PawnSettings.sencha.h>
#endif
