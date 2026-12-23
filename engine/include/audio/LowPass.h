#pragma once

// At or above this a low pass takes nothing away that anyone hears.
inline constexpr float kUnfilteredHz = 20000.0f;

// Where the highs are that a wall or a room takes away.
inline constexpr float kHighsHz = 4000.0f;
