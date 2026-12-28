#include "workspace/SceneEnvelopeProperties.h"

#include "authoring/EntityReferences.h"
#include "document/commands/ValueCommand.h"
#include "project/ProjectFiles.h"
#include "properties/SettingProperties.h"
#include "workspace/EditorWorkspace.h"

#include <commands/CommandStack.h>

#include <charconv>
#include <format>
#include <optional>

namespace
{
constexpr std::string_view kExtends = "extends";
constexpr std::string_view kIncludes = "includes";
constexpr std::string_view kAbstract = "abstract";
constexpr std::string_view kOnto = ".onto";
constexpr std::string_view kOpen = "open";
constexpr std::string_view kDelete = "delete";

struct IncludeKey
{
    std::size_t Index = 0;
    bool Onto = false;
};

std::string KeyOfInclude(std::size_t index)
{
    return std::format("{}[{}]", kIncludes, index);
}

// "includes[2]" is the third fragment, "includes[2].onto" what it goes onto.
std::optional<IncludeKey> ParseIncludeKey(std::string_view key)
{
    IncludeKey parsed{ .Onto = key.ends_with(kOnto) };
    if (parsed.Onto)
        key.remove_suffix(kOnto.size());
    if (!key.starts_with(kIncludes))
        return std::nullopt;
    const char* first = key.data() + kIncludes.size() + 1;
    const char* last = key.data() + key.size();
    if (first >= last || std::from_chars(first, last, parsed.Index).ec != std::errc{}
        || KeyOfInclude(parsed.Index) != key)
        return std::nullopt;
    return parsed;
}

PropertyNode SceneRow(std::string key, std::string label, std::string scene, std::string tooltip)
{
    PropertyNode row{ .Key = std::move(key),
                      .Descriptor = { .Kind = PropertyKind::Asset, .Label = std::move(label),
                                      .Tooltip = std::move(tooltip), .Asset = AssetType::Scene } };
    if (!scene.empty())
        row.Descriptor.Verbs.push_back({ .Id = std::string(kOpen), .Label = "Open" });
    row.Value = std::move(scene);
    return row;
}

PropertyNode IncludesRow(const SceneEnvelope& envelope)
{
    PropertyNode includes = GroupProperty(std::string(kIncludes), "Includes");
    includes.Descriptor.Tooltip = "Prefabs of one object, whose components are added to an object this one inherits, in order.";
    for (std::size_t index = 0; index < envelope.Includes.size(); ++index)
    {
        const SceneFragmentInclude& include = envelope.Includes[index];
        PropertyNode row = SceneRow(KeyOfInclude(index), std::format("Include {}", index + 1), include.Fragment, {});
        row.Descriptor.Verbs.push_back({ .Id = std::string(kDelete), .Label = "Delete", .Removes = true });
        includes.Children.push_back(std::move(row));
        includes.Children.push_back(EntityReferenceProperty(
            KeyOfInclude(index) + std::string(kOnto), "Goes onto",
            include.Onto.IsValid() ? PersistentEntityIdToString(include.Onto) : std::string{}, "The root",
            "The inherited object its components are added to."));
    }
    includes.Children.push_back(SceneRow(KeyOfInclude(envelope.Includes.size()), "Add", {}, "Choose a prefab to include."));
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
    nodes.push_back(SceneRow(std::string(kExtends), "Extends", envelope.Extends,
                             "The prefab this one starts from; whatever is not changed here comes from it."));
    nodes.push_back(IncludesRow(envelope));
    nodes.push_back(ToggleProperty(std::string(kAbstract), "Abstract", envelope.Abstract,
                                   "Only there to be extended or included: it is never placed, and the game never loads it."));
    if (!Refusal.empty() && RefusedAt == document.Revision())
        nodes.push_back(NoteProperty("refusal", "Problem", Refusal));
    ShowEntityReferences(nodes, Workspace.World);
    return nodes;
}

bool SceneEnvelopeProperties::Allows(std::string_view scene)
{
    EditorDocument& document = Workspace.World.FocusDocument();
    Refusal.clear();
    RefusedAt = document.Revision();
    return document.CanBuildFrom(scene, Refusal);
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
    if (const std::optional<IncludeKey> include = ParseIncludeKey(key))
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
    if (!value.empty() && !Allows(value))
        return PropertyEditResult::Refused;
    envelope.Extends = value;
    envelope.ExtendsId = {};
    return Apply(std::move(envelope));
}

PropertyEditResult SceneEnvelopeProperties::Include(std::size_t index, std::string_view scene)
{
    SceneEnvelope envelope = Workspace.World.FocusDocument().GetEnvelope();
    if (index > envelope.Includes.size())
        return PropertyEditResult::Gone;
    if (index < envelope.Includes.size() && envelope.Includes[index].Fragment == scene)
        return PropertyEditResult::Unchanged;
    if (scene.empty() || !Allows(scene))
        return PropertyEditResult::Refused;
    if (index == envelope.Includes.size())
        envelope.Includes.emplace_back();
    envelope.Includes[index].Fragment = scene;
    envelope.Includes[index].FragmentId = {};
    return Apply(std::move(envelope));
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
    envelope.Includes[index].Onto = *onto;
    return Apply(std::move(envelope));
}

PropertyEditResult SceneEnvelopeProperties::Act(std::string_view key, std::string_view verb, std::string_view)
{
    SceneEnvelope envelope = Workspace.World.FocusDocument().GetEnvelope();
    if (key == kExtends && verb == kOpen)
        return OpenScene(envelope.Extends);
    const std::optional<IncludeKey> include = ParseIncludeKey(key);
    if (!include.has_value() || include->Index >= envelope.Includes.size())
        return PropertyEditResult::Gone;
    const SceneFragmentInclude& fragment = envelope.Includes[include->Index];
    if (include->Onto)
        return ActOnOnto(include->Index, PersistentEntityIdToString(fragment.Onto), verb);
    if (verb == kOpen)
        return OpenScene(fragment.Fragment);
    if (verb != kDelete)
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
    const std::optional<IncludeKey> include = ParseIncludeKey(key);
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
    const std::optional<IncludeKey> include = ParseIncludeKey(key);
    if (!include.has_value() || !include->Onto)
        return {};
    return EntityReferenceCandidates(Workspace.World, InheritedIn(Workspace.World.FocusDocument()));
}
