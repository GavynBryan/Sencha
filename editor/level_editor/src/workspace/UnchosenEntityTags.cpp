#include "workspace/UnchosenEntityTags.h"

#include "authoring/RuntimeFieldText.h"
#include "document/EditorDocument.h"
#include "workspace/EntityProblems.h"
#include "workspace/EntityTagFields.h"

#include <world/serialization/ComponentSerializerRegistry.h>

#include <format>

namespace
{
std::string NameOf(const EntityTagField& field)
{
    return std::format("{} \xC2\xB7 {}", HumanizeSchemaName(field.Component.JsonKey()),
                       field.Field.Label.empty() ? HumanizeSchemaName(field.Field.Name) : std::string(field.Field.Label));
}
} // namespace

std::vector<Problem> UnchosenEntityTags::Problems(const EditorDocument& scene, const DocumentRef& document)
{
    // What an abstract prefab leaves open is chosen by what is made from it.
    if (scene.GetEnvelope().Abstract)
        return {};
    if (const SceneStamp now = SceneStamp::Of(scene); Scene != now)
    {
        Scene = now;
        Found.clear();
        const World& world = scene.GetRegistry().Components;
        VisitTagFields(world, world.GetAliveEntities(), [this](const EntityTagField& field) {
            if (!field.Field.Optional && !field.Tag.IsValid())
                Found.emplace_back(field.Entity, NameOf(field));
        });
    }
    EntityProblems problems(scene, document);
    for (const auto& [entity, field] : Found)
        problems.Add(entity, std::format("has no tag chosen for {}", field));
    return problems.Take();
}
