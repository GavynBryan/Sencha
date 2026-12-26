#pragma once

#include <ecs/EntityId.h>

class World;

// The entity whose point of view `camera` presents: its CameraSubject, or the
// camera itself when it names none.
[[nodiscard]] EntityId CameraViewSubject(const World& world, EntityId camera);

// Whether an effect for `subject` belongs in the view `camera` presents. One for
// no entity belongs in every view.
[[nodiscard]] bool CameraViewIsOwnedBy(const World& world, EntityId camera, EntityId subject);
