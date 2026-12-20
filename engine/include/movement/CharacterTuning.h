#pragma once

#include <ecs/EntityId.h>
#include <movement/MovementProfileRuntime.h>

#include <string>

class MovementProfileBindingCache;
class World;
struct MovementIntent;

// One character's tuning from its profile and the facts it stands in now. `intent` is the
// tick's own, null for a character nothing steers.
// `bindError` receives a profile's bind failure once; a caller that cannot report it
// passes null, which leaves it for one that can.
[[nodiscard]] MovementResolveResult ResolveCharacterTuning(const World& world,
                                                           EntityId entity,
                                                           const MovementIntent* intent,
                                                           MovementProfileBindingCache& bindings,
                                                           std::string* bindError,
                                                           bool collectTrace = false);
