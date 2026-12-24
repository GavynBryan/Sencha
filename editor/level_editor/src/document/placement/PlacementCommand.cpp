#include "PlacementCommand.h"

#include "ChainBuild.h"
#include "PlacementRules.h"
#include "PlacementSession.h"

#include "commands/CommandStack.h"
#include "document/EditorDocument.h"
#include "document/EntityChangeSet.h"
#include "document/commands/BuildEntitiesCommand.h"
#include "document/commands/PlaceEntityCommand.h"

#include <world/serialization/ComponentSerializerRegistry.h>

namespace
{
std::vector<EntityId> PlaceScene(const std::string& source, const Transform3f& placement, EditorDocument& document,
                                 EntityChangeRecorder& recorder)
{
    const SceneInstanceId placed = document.PlaceSceneInstance(source, placement);
    if (!placed.IsValid())
        return {};
    recorder.Placed(placed);
    return { document.GetScene().EntityWithPersistentId(PersistentEntityId{ placed.Value }) };
}
} // namespace

std::string PlacementRefusal(const PlacementSubject& subject, EntityId landedOn, EditorDocument& document)
{
    if (subject.What == PlacementSubject::Kind::SceneSource)
    {
        std::string error;
        return document.CanPlaceSceneSource(subject.Key, &error) ? std::string{} : error;
    }
    if (subject.Key.empty())
        return {};
    const IComponentSerializer* serializer = EditorSceneSerializers().FindByJsonKey(subject.Key);
    if (serializer == nullptr || serializer->Placement().Label.empty())
        return "'" + subject.Key + "' is not a component that places on its own";
    const PlacementRules& rules = PlacementRulesOf(subject.Key);
    return rules.Refusal != nullptr ? rules.Refusal(subject.HeldAssetPath, landedOn, document) : std::string{};
}

std::unique_ptr<ICommand> MakePlacementCommand(const PendingPlacement& pending, EditorDocument& document,
                                               SelectionService& selection)
{
    if (!pending.Refusal.empty() || !PlacementRefusal(pending.Subject, pending.LandedOn, document).empty())
        return nullptr;
    if (pending.Chain)
        return std::make_unique<BuildEntitiesCommand>(
            [prefab = pending.Subject.Key, plan = *pending.Chain](EditorDocument& into, EntityChangeRecorder& recorder) {
                return BuildChain(prefab, plan, into, recorder);
            },
            document, selection);
    if (pending.Subject.What == PlacementSubject::Kind::SceneSource)
        return std::make_unique<BuildEntitiesCommand>(
            [source = pending.Subject.Key, at = pending.Placement](EditorDocument& into, EntityChangeRecorder& recorder) {
                return PlaceScene(source, at, into, recorder);
            },
            document, selection);
    const PlacementRules& rules = PlacementRulesOf(pending.Subject.Key);
    const EntityId parent = rules.ParentOn != nullptr ? rules.ParentOn(document, pending.LandedOn) : EntityId{};
    return std::make_unique<PlaceEntityCommand>(pending.Subject.Key, pending.Placement, document, selection,
                                                pending.Subject.HeldAssetPath, parent);
}

std::optional<PendingPlacement> PlacePending(PlacementSession& session, EditorDocument& document,
                                             SelectionService& selection, CommandStack& commands)
{
    std::optional<PendingPlacement> placed = session.Commit();
    if (!placed.has_value())
        return std::nullopt;
    std::unique_ptr<ICommand> command = MakePlacementCommand(*placed, document, selection);
    if (command == nullptr)
        return std::nullopt;
    commands.Execute(std::move(command));
    return placed;
}
