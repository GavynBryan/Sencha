#pragma once

#include <ecs/EntityId.h>
#include <physics/components/Collider.h>

#include <optional>
#include <vector>

class EditorDocument;
struct CookDiagnostic;

// The sensor an entity of the document has in the game: its collider, or the box its brush cooks to.
[[nodiscard]] std::optional<Collider> SensorInGame(const EditorDocument& document, EntityId entity);

// Warns of sensor components on something that is no sensor, and of filters where they apply only in part.
void WarnOfMisplacedSensorComponents(const EditorDocument& document, std::vector<CookDiagnostic>& diagnostics);
