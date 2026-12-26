#pragma once

#include <ecs/EntityId.h>
#include <logic/decision/DecisionAgentLacks.h>
#include <world/registry/RegistryId.h>

#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

class DataDocumentStore;
class EditorDocument;
struct RuntimeAssets;

// One entity with a decision profile, held against what that profile uses.
struct DecisionAgentCheck
{
    EntityId Entity{};
    // Empty when the component that takes a profile names none.
    std::string Profile{};
    // Why its profile cannot be checked, to follow "the agent".
    std::string Unread{};
    std::vector<DecisionAgentLack> Lacks{};
};

// A scene's entities whose component takes a decision profile, each asked what the running game would ask of it at its
// first decision (FindDecisionAgentLacks), with the profile and its tactics as they stand unsaved.
class DecisionAgentChecks
{
public:
    DecisionAgentChecks(RuntimeAssets& assets, const DataDocumentStore& documents);

    // Worked out again only when the scene, a profile or a tactic changed. Valid until the next call.
    [[nodiscard]] std::span<const DecisionAgentCheck> Of(const EditorDocument& document);

private:
    struct BoundProfile
    {
        std::optional<DecisionProfile> Profile{};
        TacticTable Tactics{};
        std::string Problem{};
    };

    // Whether anything it says may have changed.
    [[nodiscard]] bool Refresh(const EditorDocument& document);
    [[nodiscard]] bool Bind(const EditorDocument& document, const std::string& path, BoundProfile& bound);
    [[nodiscard]] bool TakesDecisionProfile(std::string_view dataSubtype) const;
    [[nodiscard]] std::map<EntityId, std::string> ProfilesIn(const EditorDocument& document) const;
    [[nodiscard]] DecisionAgentCheck Check(const EditorDocument& document, EntityId entity, const std::string& path);

    RuntimeAssets& Assets;
    const DataDocumentStore& Documents;
    std::map<std::string, BoundProfile, std::less<>> Profiles;
    std::vector<DecisionAgentCheck> Checked;
    RegistryId Scene;
    std::uint64_t SceneRevision = 0;
    // Moves without a revision when placed prefabs are read again.
    std::uint64_t SceneStructure = 0;
    std::uint64_t DataRevision = 0;
};
