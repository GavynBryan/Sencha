#pragma once

#include <input/InputAction.h>

//=============================================================================
// MovementInputBinding
//
// Which actions steer a controlled body, named by the game as it names the
// look action (LookInputBinding), so no engine type carries a game's input
// vocabulary. An action left unnamed is never pressed: a game without crouch
// leaves Crouch alone.
//=============================================================================
struct MovementInputBinding
{
    InputActionId Move{};
    InputActionId Jump{};
    InputActionId Crouch{};
};
