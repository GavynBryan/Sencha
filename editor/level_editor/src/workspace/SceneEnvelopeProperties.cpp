#include "workspace/SceneEnvelopeProperties.h"

#include "authoring/EntityReferences.h"
#include "document/commands/ValueCommand.h"
#include "project/ProjectFiles.h"
#include "properties/CompositionProperties.h"
#include "properties/SettingProperties.h"
#include "workspace/EditorWorkspace.h"

#include <commands/CommandStack.h>

#include <format>
#include <optional>

namespace
{
constexpr std::string_view kExtends = "extends";
constexpr std::string_view kIncludes = "includes";
constexpr std::string_view kAbstract = "abstract";
constexpr std::string_view kOnto = ".onto";

struct SceneIncludeKey
{
    std::size_t Index = 0;
    bool Onto = false;
};

// "includes[2]" is the third fragment, "includes[2].onto" what it goes onto.
std::optional<SceneIncludeKey> ParseIncludeKey(std::string_view key)
{
    const bool onto = key.ends_with(kOnto);
    if (onto)
        key.remove_suffix(kOnto.size());
    const std::optional<std::size_t> index = IncludeIndex(kIncludes, key);
    return index.has_value() ? std::optional(SceneIncludeKey{ *index, onto }) : std::nullopt;
}

PropertyNode IncludesRow(const SceneEnvelope& envelope)
{
    PropertyNode includes = GroupProperty(std::string(kIncludes), "Includes");
    includes.Descriptor.Tooltip = "Prefabs of one object, whose components are added to an object this one inherits, in order.";
    for (std::size_t index = 0; index < envelope.Includes.size(); ++index)
    {
        const SceneFragmentInclude& include = envelope.Includes[index];
        includes.Children.push_back(IncludeProperty(kIncludes, index, include.Fragment, AssetType::Scene));
        includes.Children.push_back(EntityReferenceProperty(
            IncludeKey(kIncludes, index) + std::string(kOnto), "Goes onto",
            include.Onto.IsValid() ? PersistentEntityIdToString(include.Onto) : std::string{}, "The root",
            "The inherited object its components are added to."));
    }
    includes.Children.push_back(
        AddIncludeProperty(kIncludes, envelope.Includes.size(), "Choose a prefab to include.", AssetType::Scene));
    return includes;
}

EntityReferenceFilter InheritedIn(const EditorDocument& document)
{
    return { .Within = &document,
             .Admits = [](const EntityReferenceSubject& subject) { return subject.Document.IsInherited(subject.Entity); } };
}
} // namespace

std::vector<PropertyNode> SceneEnvelopeProperties::Nodes() const
{
    const EditorDocument& document = Workspace.World.FocusDocument();
    const SceneEnvelope& envelope = document.GetEnvelope();
    std::vector<PropertyNode> nodes;
    nodes.push_back(SourceProperty(std::string(kExtends), "Extends", envelope.Extends,
                             "The prefab this one starts from; whatever is not changed here comes from it.", AssetType::Scene));
    nodes.push_back(IncludesRow(envelope));
    nodes.push_back(ToggleProperty(std::string(kAbstract), "Abstract", envelope.Abstract,
                                   "Only there to be extended or included: it is never placed, and the game never loads it."));
    if (!Refusal.empty() && Refused == &document && RefusedAt == document.Revision())
        nodes.push_back(NoteProperty("refusal", "Problem", Refusal));
    ShowEntityReferences(nodes, Workspace.World);
    return nodes;
}

PropertyEditResult SceneEnvelopeProperties::ApplyChoice(SceneEnvelope edited, std::string_view scene)
{
    EditorDocument& document = Workspace.World.FocusDocument();
    Refusal.clear();
    std::string reason;
    if (document.CanBuildFrom(edited, reason))
        return Apply(std::move(edited));
    Refusal = std::format("'{}' cannot be used: {}", scene, reason);
    Refused = &document;
    RefusedAt = document.Revision();
    return PropertyEditResult::Refused;
}

PropertyEditResult SceneEnvelopeProperties::Apply(SceneEnvelope edited)
{
    EditorDocument& document = Workspace.World.FocusDocument();
    if (edited == document.GetEnvelope())
        return PropertyEditResult::Unchanged;
    Workspace.Commands.Execute(MakeSetEnvelopeCommand(std::move(edited), document));
    return PropertyEditResult::Applied;
}

PropertyEditResult SceneEnvelopeProperties::CommitEdit(std::string_view key, std::string_view value)
{
    SceneEnvelope envelope = Workspace.World.FocusDocument().GetEnvelope();
    if (const std::optional<SceneIncludeKey> include = ParseIncludeKey(key))
        return include->Onto ? PutOnto(include->Index, value) : Include(include->Index, value);
    if (key == kAbstract)
    {
        const std::optional<bool> on = ParseToggle(value);
        if (!on.has_value())
            return PropertyEditResult::Refused;
        envelope.Abstract = *on;
        return Apply(std::move(envelope));
    }
    if (key != kExtends)
        return PropertyEditResult::Gone;
    if (value == envelope.Extends)
        return PropertyEditResult::Unchanged;
    envelope.Extends = value;
    envelope.ExtendsId = {};
    return value.empty() ? Apply(std::move(envelope)) : ApplyChoice(std::move(envelope), value);
}

PropertyEditResult SceneEnvelopeProperties::Include(std::size_t index, std::string_view scene)
{
    SceneEnvelope envelope = Workspace.World.FocusDocument().GetEnvelope();
    if (index > envelope.Includes.size())
        return PropertyEditResult::Gone;
    if (index < envelope.Includes.size() && envelope.Includes[index].Fragment == scene)
        return PropertyEditResult::Unchanged;
    if (scene.empty())
        return PropertyEditResult::Refused;
    if (index == envelope.Includes.size())
        envelope.Includes.emplace_back();
    envelope.Includes[index].Fragment = scene;
    envelope.Includes[index].FragmentId = {};
    return ApplyChoice(std::move(envelope), scene);
}

PropertyEditResult SceneEnvelopeProperties::PutOnto(std::size_t index, std::string_view entity)
{
    SceneEnvelope envelope = Workspace.World.FocusDocument().GetEnvelope();
    if (index >= envelope.Includes.size())
        return PropertyEditResult::Gone;
    const std::optional<PersistentEntityId> onto =
        entity.empty() ? PersistentEntityId{} : PersistentEntityIdFromString(entity);
    if (!onto.has_value())
        return PropertyEditResult::Refused;
    SceneFragmentInclude& include = envelope.Includes[index];
    include.Onto = *onto;
    const std::string fragment = include.Fragment;
    return ApplyChoice(std::move(envelope), fragment);
}

PropertyEditResult SceneEnvelopeProperties::Act(std::string_view key, std::string_view verb, std::string_view)
{
    SceneEnvelope envelope = Workspace.World.FocusDocument().GetEnvelope();
    if (key == kExtends && verb == kOpenSourceVerb)
        return OpenScene(envelope.Extends);
    const std::optional<SceneIncludeKey> include = ParseIncludeKey(key);
    if (!include.has_value() || include->Index >= envelope.Includes.size())
        return PropertyEditResult::Gone;
    const SceneFragmentInclude& fragment = envelope.Includes[include->Index];
    if (include->Onto)
        return ActOnOnto(include->Index, PersistentEntityIdToString(fragment.Onto), verb);
    if (verb == kOpenSourceVerb)
        return OpenScene(fragment.Fragment);
    if (verb != kDeleteIncludeVerb)
        return PropertyEditResult::Gone;
    envelope.Includes.erase(envelope.Includes.begin() + static_cast<std::ptrdiff_t>(include->Index));
    return Apply(std::move(envelope));
}

PropertyEditResult SceneEnvelopeProperties::ActOnOnto(std::size_t index, std::string_view entity, std::string_view verb)
{
    if (verb == EntityReferenceVerbs::Clear)
        return PutOnto(index, {});
    if (verb != EntityReferenceVerbs::Select)
        return PropertyEditResult::Gone;
    return SelectEntityReference(Workspace.World, Workspace.Selection, Workspace.Commands, entity)
        ? PropertyEditResult::Applied
        : PropertyEditResult::Refused;
}

PropertyEditResult SceneEnvelopeProperties::OpenScene(const std::string& scene) const
{
    return Open && Open(scene) ? PropertyEditResult::Applied : PropertyEditResult::Refused;
}

std::vector<std::string> SceneEnvelopeProperties::Candidates(std::string_view key) const
{
    const std::optional<SceneIncludeKey> include = ParseIncludeKey(key);
    if (key != kExtends && (!include.has_value() || include->Onto))
        return {};
    const EditorDocument& document = Workspace.World.FocusDocument();
    const std::string own = document.SourceAssetPath();
    std::vector<std::string> scenes;
    for (const ProjectFile& file : ScanProjectFiles(document.ContentRoots()))
        if (file.Extension == ".sscene" && file.AssetPath != own)
            scenes.push_back(file.AssetPath);
    return scenes;
}

std::vector<EntityReferenceChoice> SceneEnvelopeProperties::ReferenceChoices(std::string_view key) const
{
    const std::optional<SceneIncludeKey> include = ParseIncludeKey(key);
    if (!include.has_value() || !include->Onto)
        return {};
    return EntityReferenceCandidates(Workspace.World, InheritedIn(Workspace.World.FocusDocument()));
}
