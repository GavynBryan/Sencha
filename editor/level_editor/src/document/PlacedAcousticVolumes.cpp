#include "PlacedAcousticVolumes.h"

#include "EditorDocument.h"
#include "PlacedComponents.h"
#include "PlacedSensors.h"

#include <physics/components/Collider.h>
#include <spatial/acoustic/AcousticVolumes.h>

#include <optional>

namespace
{
template <typename Component>
void AddPlaced(const EditorDocument& document, AcousticVolumes& into)
{
    ForEachPlacedComponent<Component>(document, [&](EntityId entity, const Component& component, const Transform3f& place) {
        if (const std::optional<Collider> sensor = SensorInGame(document, entity))
            into.Add(component, *sensor, place);
    });
}

} // namespace

void AddPlacedVolumes(const EditorDocument& document, AcousticVolumes& into)
{
    AddPlaced<AcousticRoom>(document, into);
    AddPlaced<AcousticEdge>(document, into);
}
