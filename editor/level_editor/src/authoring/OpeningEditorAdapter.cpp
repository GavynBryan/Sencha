#include "OpeningEditorAdapter.h"

#include "authoring/EntityReferences.h"
#include "commands/CommandStack.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/LinkAuthoring.h"
#include "document/SpaceComponents.h"
#include "document/WorldDocument.h"
#include "document/commands/LinkPairCommands.h"

#include <zone/WorldConnectionComponents.h>

#include <optional>
#include <string>
#include <string_view>

namespace
{
constexpr std::string_view kLinkTo = "link_to";

class OpeningEditorAdapter final : public IEditorComponentAdapter
{
public:
    ComponentTypeId Type() const override { return ResolveComponentTypeId<Opening>(); }
    bool AuthorsInspectorRows() const override { return true; }
    bool InspectorRowsFollowFields() const override { return true; }

    std::vector<PropertyNode> InspectorNodes(const EditorComponentInspectorContext& context) const override
    {
        if (!context.World.IsWorld() || !context.Document.GetRegistry().Zone.IsValid())
            return {};
        return { EntityReferenceProperty(std::string(kLinkTo), "Link To Opening", {}, "Choose an opening",
                                         "Joins this opening to another in any open zone with a world link: an "
                                         "aperture stands in each, and this one's is selected.") };
    }

    std::optional<EntityReferenceFilter> ReferenceFilter(const EditorComponentInspectorContext& context,
                                                         std::string_view key) const override
    {
        if (key != kLinkTo || !context.World.IsWorld())
            return std::nullopt;
        return OtherOpenings(context);
    }

    // The pair is made with this zone focused: the commands write each
    // document directly, so the focus and its undo history stay.
    PropertyEditResult SetInspectorValue(EditorComponentInspectorContext& context, std::string_view key,
                                         std::string_view value) const override
    {
        if (key != kLinkTo)
            return PropertyEditResult::Gone;
        const std::optional<PersistentEntityId> target = PersistentEntityIdFromString(value);
        const std::optional<EntityReferenceSubject> other =
            target.has_value() ? AdmittedEntityReference(context.World, OtherOpenings(context), *target) : std::nullopt;
        if (!other.has_value())
            return PropertyEditResult::Refused;
        const std::optional<OpeningShape> from = OpeningShapeOf(context.Scene, context.Entity);
        const std::optional<OpeningShape> to = OpeningShapeOf(other->Document.GetScene(), other->Entity);
        const ZoneId fromZone = context.Document.GetRegistry().Zone;
        const ZoneId toZone = other->Document.GetRegistry().Zone;
        if (!from.has_value() || !to.has_value() || !fromZone.IsValid() || !toZone.IsValid())
            return PropertyEditResult::Refused;
        PlacedLink placed = MakeLinkBetweenOpenings(context.World, { fromZone, *from }, { toZone, *to },
                                                    DockDirectionBoth, &context.Selection);
        if (placed.Command == nullptr)
            return PropertyEditResult::Refused;
        context.Commands.Execute(std::move(placed.Command));
        return PropertyEditResult::Applied;
    }

private:
    static EntityReferenceFilter OtherOpenings(const EditorComponentInspectorContext& context)
    {
        return EntityReferenceFilter{
            .Within = nullptr,
            .Admits = [&self = context.Document, entity = context.Entity](const EntityReferenceSubject& subject) {
                return subject.Components.HasComponent<Opening>(subject.Entity)
                    && (&subject.Document != &self || subject.Entity != entity);
            },
        };
    }
};
} // namespace

std::unique_ptr<IEditorComponentAdapter> MakeOpeningEditorAdapter()
{
    return std::make_unique<OpeningEditorAdapter>();
}
