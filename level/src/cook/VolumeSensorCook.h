#pragma once

#include <ecs/EntityId.h>
#include <physics/components/Collider.h>

#include <optional>
#include <string>

class EditorScene;
struct BrushEvaluationPolicy;

// Whether the entity is a brush that is in the game as a sensor: a VolumeSensor one that is not hidden.
[[nodiscard]] bool CooksToSensor(const EditorScene& scene, EntityId entity);

// The sensor a VolumeSensor brush cooks to: the box its one piece is, posed in
// its entity's body frame with its scale baked in. Null, with `reason`, when
// the volume is not exactly one box.
[[nodiscard]] std::optional<Collider> CookVolumeSensor(const EditorScene& scene, EntityId entity,
                                                       const BrushEvaluationPolicy& policy, std::string& reason);
