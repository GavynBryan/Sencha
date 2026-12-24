#include "PlacedSensors.h"

#include "EditorDocument.h"
#include "EntityLabel.h"
#include "PlacedComponents.h"
#include "VolumeSensorCook.h"

#include <assets/cook/CookDiagnostic.h>
#include <physics/components/FluidVolume.h>
#include <physics/components/SensorFilter.h>
#include <spatial/acoustic/AcousticEdge.h>
#include <spatial/acoustic/AcousticRoom.h>

#include <format>
#include <string>
#include <string_view>

namespace
{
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
                                .Rule = "sensor.missing",
                                .Message = std::format("the {} on '{}' does nothing: a brush needs volume_sensor beside "
                                                       "it, and anything else a collider that is a sensor",
                                                       name, EntityLabel(document, entity)) });
    });
}

void WarnOfFilteredFluids(const EditorDocument& document, std::vector<CookDiagnostic>& diagnostics)
{
    ForEachPlacedComponent<SensorFilter>(document, [&](EntityId entity, const SensorFilter&, const Transform3f&) {
        if (document.GetRegistry().Components.TryGetIfRegistered<FluidVolume>(entity) == nullptr)
            return;
        diagnostics.push_back({ .Severity = CookDiagnosticSeverity::Warning,
                                .Rule = "sensor.filtered_fluid",
                                .Message = std::format("the sensor filter on the fluid '{}' only stops what it keeps out "
                                                       "from floating: characters still swim in it, and the camera is "
                                                       "still under it",
                                                       EntityLabel(document, entity)) });
    });
}
} // namespace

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

void WarnOfMisplacedSensorComponents(const EditorDocument& document, std::vector<CookDiagnostic>& diagnostics)
{
    WarnOf<AcousticRoom>(document, "acoustic room", diagnostics);
    WarnOf<AcousticEdge>(document, "acoustic edge", diagnostics);
    WarnOf<SensorFilter>(document, "sensor filter", diagnostics);
    WarnOfFilteredFluids(document, diagnostics);
}
