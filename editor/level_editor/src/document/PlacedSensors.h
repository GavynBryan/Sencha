#pragma once

#include <ecs/EntityId.h>
#include <physics/components/Collider.h>

#include <optional>
#include <vector>

class EditorDocument;
struct CookDiagnostic;

// The sensor an entity of the document has in the game: its collider, or the box its brush cooks to.
[[nodiscard]] std::optional<Collider> SensorInGame(const EditorDocument& document, EntityId entity);

// One for each component that says something about a sensor where it does nothing, or not all it says.
void WarnOfMisplacedSensorComponents(const EditorDocument& document, std::vector<CookDiagnostic>& diagnostics);
