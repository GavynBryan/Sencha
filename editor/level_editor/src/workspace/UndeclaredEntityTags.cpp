#include "workspace/UndeclaredEntityTags.h"

#include "authoring/ComponentPropertySource.h"
#include "document/WorldDocument.h"
#include "vocabulary/TagDeclarations.h"
#include "workspace/EditorWorkspace.h"
#include "workspace/EntityProblems.h"
#include "workspace/EntityTagFields.h"

#include <gameplay_tags/GameplayTagContainer.h>
#include <gameplay_tags/GameplayTagRegistry.h>

#include <algorithm>
#include <format>
#include <span>
#include <utility>

namespace
{
using TagVisitor = std::function<void(EntityId, GameplayTagId)>;
using Entities = std::span<const EntityId>;

void VisitCarriedTags(const World& world, Entities entities, const TagVisitor& visit)
{
    if (!world.IsRegistered<GameplayTagContainer>())
        return;
    for (const EntityId entity : entities)
        if (const auto* held = world.TryGet<GameplayTagContainer>(entity))
            for (std::uint8_t i = 0; i < held->Count; ++i)
                visit(entity, held->Tags[i]);
}

} // namespace

UndeclaredEntityTags::UndeclaredEntityTags(EditorWorkspace& workspace, const ComponentPropertySource& components,
                                           TagDeclarations& declarations, std::function<void(std::string)> refused)
    : Level(workspace.World)
    , Components(components)
    , Declarations(declarations)
    , SelectedRows(declarations, [this] { return OnSelected(); }, std::move(refused))
{
}

void UndeclaredEntityTags::Update()
{
    if (OfferedRevision == Declarations.Revision())
        return;
    OfferedRevision = Declarations.Revision();
    Level.DeclareContentTags();
}

std::vector<Problem> UndeclaredEntityTags::Problems(const DocumentRef& document)
{
    EntityProblems problems(Level.FocusDocument(), document);
    for (const auto& [entity, tags] : InFocusScene())
        for (const std::string& tag : tags)
            problems.Add(entity, std::format("names the tag '{}', which no file declares", tag));
    return problems.Take();
}

const UndeclaredEntityTags::TagsByEntity& UndeclaredEntityTags::InFocusScene()
{
    const EditorDocument& scene = Level.FocusDocument();
    const SceneStamp now = SceneStamp::Of(scene);
    if (Scene == now && DeclarationsRevision == Declarations.Revision())
        return Found;
    Scene = now;
    DeclarationsRevision = Declarations.Revision();
    Found = Find(scene);
    return Found;
}

UndeclaredEntityTags::TagsByEntity UndeclaredEntityTags::Find(const EditorDocument& scene) const
{
    const World& world = scene.GetRegistry().Components;
    const GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>();
    if (tags == nullptr)
        return {};
    std::vector<GameplayTagId> undeclared;
    for (GameplayTagId tag{ 1 }; tag.Value <= tags->Size(); ++tag.Value)
        if (!Declarations.IsDeclared(tags->GetName(tag)))
            undeclared.push_back(tag);
    // As a scene nearly always is, and then no entity needs looking at.
    if (undeclared.empty())
        return {};

    TagsByEntity found;
    const TagVisitor take = [&](EntityId entity, GameplayTagId tag) {
        if (std::ranges::find(undeclared, tag) == undeclared.end())
            return;
        std::vector<std::string>& named = found[entity];
        if (std::ranges::find(named, tags->GetName(tag)) == named.end())
            named.emplace_back(tags->GetName(tag));
    };
    const std::vector<EntityId> entities = world.GetAliveEntities();
    VisitCarriedTags(world, entities, take);
    VisitTagFields(world, entities, [&](const EntityTagField& field) { take(field.Entity, field.Tag); });
    return found;
}

std::vector<std::string> UndeclaredEntityTags::OnSelected()
{
    if (Components.Entities().size() != 1)
        return {};
    const TagsByEntity& found = InFocusScene();
    const auto selected = found.find(Components.Entity());
    return selected != found.end() ? selected->second : std::vector<std::string>{};
}
