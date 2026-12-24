#pragma once

#include <ecs/EntityId.h>
#include <physics/components/Collider.h>

#include <optional>
#include <vector>

class EditorDocument;
struct CookDiagnostic;

// The sensor an entity of the document has in the game: its collider, or the box its brush cooks to.
[[nodiscard]] std::optional<Collider> SensorInGame(const EditorDocument& document, EntityId entity);

// One for each component that only says something about a sensor, on something that is none.
void WarnOfComponentsWithoutSensor(const EditorDocument& document, std::vector<CookDiagnostic>& diagnostics);
