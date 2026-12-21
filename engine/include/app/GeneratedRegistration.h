#pragma once

#include <string_view>

class ComponentRegistrar;
class World;

// What a module's annotated headers declare, registered in one call each. The
// build writes both from the COMPONENT_HEADERS and API_HEADERS given to
// sencha_game_module, so adding a component or a verb is editing its header.

// Every SENCHA_COMPONENT. Call from Game::OnRegisterComponents.
void RegisterGeneratedComponents(ComponentRegistrar& registrar);

// Every SENCHA_VERB, SENCHA_LEASE, SENCHA_QUERY and SENCHA_EVENT. Call from
// Game::OnRegisterVocabulary. `provider` is the name errors and the vocabulary
// reference give them. The engine reads the catalog's errors after that hook and
// refuses to start on any, so a game may ignore the result.
bool DeclareGeneratedVocabulary(World& world, std::string_view provider);
