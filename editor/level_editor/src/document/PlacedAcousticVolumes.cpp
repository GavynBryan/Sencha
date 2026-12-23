#include "PlacedAcousticVolumes.h"

#include "EditorDocument.h"
#include "EntityLabel.h"
#include "PlacedComponents.h"
#include "VolumeSensorCook.h"

#include <assets/cook/CookDiagnostic.h>
#include <physics/components/Collider.h>
#include <spatial/acoustic/AcousticVolumes.h>

#include <format>
#include <optional>
#include <string>
#include <string_view>

namespace
{
std::optional<Collider> SensorInGame(const EditorDocument& document, EntityId entity)
{
    const EditorScene& scene = document.GetScene();
    if (scene.TryGetBrush(entity) != nullptr)
    {
        std::string reason; // the cook of the level says it
        return CooksToSensor(scene, entity)
            ? CookVolumeSensor(scene, entity, scene.InteractiveEvaluationPolicy(), reason)
            : std::nullopt;
    }
    const Collider* collider = document.GetRegistry().Components.TryGetIfRegistered<Collider>(entity);
    return collider != nullptr && collider->IsTrigger ? std::optional(*collider) : std::nullopt;
}

template <typename Component>
void AddPlaced(const EditorDocument& document, AcousticVolumes& into)
{
    ForEachPlacedComponent<Component>(document, [&](EntityId entity, const Component& component, const Transform3f& place) {
        if (const std::optional<Collider> sensor = SensorInGame(document, entity))
            into.Add(component, *sensor, place);
    });
}

template <typename Component>
void WarnOf(const EditorDocument& document, std::string_view name, std::vector<CookDiagnostic>& diagnostics)
{
    const EditorScene& scene = document.GetScene();
    ForEachPlacedComponent<Component>(document, [&](EntityId entity, const Component&, const Transform3f&) {
        const bool isBrush = scene.TryGetBrush(entity) != nullptr;
        const bool isHiddenBrush = isBrush && !scene.IsEntityEffectivelyVisible(entity);
        // A sensor brush that is not one box is refused by name in the cook of the scene.
        const bool isSensor = isBrush ? CooksToSensor(scene, entity) : SensorInGame(document, entity).has_value();
        if (isHiddenBrush || isSensor)
            return;
        diagnostics.push_back({ .Severity = CookDiagnosticSeverity::Warning,
                                .Rule = "acoustic.volume.no_sensor",
                                .Message = std::format("the {} on '{}' does nothing: a brush needs volume_sensor beside "
                                                       "it, and anything else a collider that is a sensor",
                                                       name, EntityLabel(document, entity)) });
    });
}
} // namespace

void AddPlacedVolumes(const EditorDocument& document, AcousticVolumes& into)
{
    AddPlaced<AcousticRoom>(document, into);
    AddPlaced<AcousticEdge>(document, into);
}

void WarnOfVolumesWithoutSensor(const EditorDocument& document, std::vector<CookDiagnostic>& diagnostics)
{
    WarnOf<AcousticRoom>(document, "acoustic room", diagnostics);
    WarnOf<AcousticEdge>(document, "acoustic edge", diagnostics);
}
