#pragma once

#include <ecs/ComponentAnnotations.h>

// Present while something else places a character, as its seat does: its mover keeps its body where it is
// put and moves it nowhere. Held by the seated locomotion mode; nothing else adds or removes it.
struct SENCHA_COMPONENT("sencha.physics.mover_suspended") CharacterMoverSuspended
{
};

#if !defined(SENCHA_CODEGEN)
#  include <physics/components/CharacterMoverSuspended.sencha.h>
#endif
