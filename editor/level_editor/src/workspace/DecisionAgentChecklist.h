#pragma once

#include "problems/ProblemList.h"
#include "properties/PropertySource.h"
#include "workspace/DecisionAgentChecks.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class ComponentPropertySource;
class EditorWorkspace;

//=============================================================================
// DecisionAgentChecklist
// What the one selected entity still needs for its decision profile to work on
// it, a row each with the verb that gives it, and every such lack in the scene
// as a problem. A verb is an edit of the entity's components, one step.
//=============================================================================
class DecisionAgentChecklist final : public ReadOnlyPropertySource
{
public:
    // Edits through `components`, which must outlive it.
    DecisionAgentChecklist(EditorWorkspace& workspace, ComponentPropertySource& components, RuntimeAssets& assets,
                           const DataDocumentStore& documents);

    // Located by the entity's persistent id. What a prefab lacks is said once however often the scene places it.
    [[nodiscard]] std::vector<Problem> Problems(const DocumentRef& document);

    // Empty for an entity that takes no decision profile.
    [[nodiscard]] std::vector<PropertyNode> Nodes() const override;
    PropertyEditResult Act(std::string_view key, std::string_view verb, std::string_view choice) override;

private:
    // What a row's verb does: a component added, or a value given to a field or list of one.
    struct Fix
    {
        PropertyVerb Verb;
        enum class Kind : std::uint8_t { Add, Set, Grant } Does = Kind::Add;
        // Add: the component's key. Otherwise the property's.
        std::string Target;
        // What it is set to or granted, unless the verb has choices.
        std::string Value{};
    };
    struct Row
    {
        std::string Key;
        std::string Label;
        std::string Text;
        std::vector<Fix> Fixes{};
    };

    [[nodiscard]] const DecisionAgentCheck* Selected() const;
    [[nodiscard]] std::vector<Row> RowsFor(const DecisionAgentCheck& check) const;
    [[nodiscard]] Row RowFor(const DecisionAgentCheck& check, const DecisionAgentLack& lack) const;
    [[nodiscard]] std::optional<Row> MovementRow(EntityId entity) const;
    // None for a component no scene can be given.
    [[nodiscard]] std::vector<Fix> Adding(ComponentTypeId component) const;
    [[nodiscard]] std::vector<Fix> GroupFixes(EntityId entity) const;
    [[nodiscard]] const std::vector<std::string>& BuildProfiles() const;
    [[nodiscard]] const World& Entities() const;

    EditorWorkspace& Workspace;
    ComponentPropertySource& Components;
    const DataDocumentStore& Documents;
    mutable DecisionAgentChecks Checks;
    // Read off the disk again only when some data asset changed.
    mutable std::vector<std::string> KnownBuildProfiles;
    mutable std::optional<std::uint64_t> BuildProfilesReadAt;
};
