#include "workspace/DecisionAgentChecklist.h"

#include "authoring/ComponentPropertySource.h"
#include "authoring/RuntimeFieldText.h"
#include "cook/NavigationCookInput.h"
#include "data/DataDocumentStore.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "document/EntityLabel.h"
#include "properties/SettingProperties.h"
#include "workspace/EditorWorkspace.h"
#include "workspace/LevelLocation.h"

#include <abilities/AbilityGrants.h>
#include <abilities/AbilityRegistry.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <movement/MovementProfileData.h>
#include <movement/components/CharacterMovement.h>
#include <movement/components/MovementTuning.h>
#include <navigation/NavAgent.h>
#include <perception/HearingSensor.h>
#include <perception/ObservationSharing.h>
#include <spatial/sight/SightComponents.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <algorithm>
#include <cctype>
#include <format>
#include <iterator>
#include <set>
#include <utility>

namespace
{
std::string AsSentence(std::string text)
{
    if (!text.empty())
        text.front() = static_cast<char>(std::toupper(static_cast<unsigned char>(text.front())));
    return text + ".";
}

std::string ComponentLabel(ComponentTypeId component, std::string_view name)
{
    const IComponentSerializer* serializer = EditorSceneSerializers().FindByType(component);
    return serializer != nullptr ? HumanizeSchemaName(serializer->JsonKey()) : std::string(name);
}

std::string AbilityLabel(const World& world, std::string_view path)
{
    const AbilityRegistry* abilities = world.TryGetResource<AbilityRegistry>();
    const AbilityDefinition* ability = abilities != nullptr ? abilities->Get(abilities->Find(path)) : nullptr;
    return ability != nullptr && !ability->DisplayName.empty() ? ability->DisplayName : std::string(path);
}
} // namespace

DecisionAgentChecklist::DecisionAgentChecklist(EditorWorkspace& workspace, ComponentPropertySource& components,
                                               RuntimeAssets& assets, const DataDocumentStore& documents)
    : Workspace(workspace)
    , Components(components)
    , Documents(documents)
    , Checks(assets, documents)
{
}

const World& DecisionAgentChecklist::Entities() const
{
    return std::as_const(Workspace.World.FocusDocument()).GetRegistry().Components;
}

const DecisionAgentCheck* DecisionAgentChecklist::Selected() const
{
    if (Components.Entities().size() != 1)
        return nullptr;
    const std::span<const DecisionAgentCheck> checks = Checks.Of(Workspace.World.FocusDocument());
    const auto found = std::ranges::find(checks, Components.Entity(), &DecisionAgentCheck::Entity);
    return found != checks.end() ? &*found : nullptr;
}

std::vector<Problem> DecisionAgentChecklist::Problems(const DocumentRef& document)
{
    const EditorDocument& scene = Workspace.World.FocusDocument();
    std::vector<Problem> problems;
    std::set<std::pair<std::string, std::string>> saidOfPrefab;
    const auto report = [&](const DecisionAgentCheck& check, const std::string& what) {
        const bool placed = scene.IsSceneInstanceMember(check.Entity);
        if (placed && !saidOfPrefab.emplace(scene.SceneInstanceSourceOf(check.Entity), what).second)
            return;
        problems.push_back({ .Severity = ProblemSeverity::Warning,
                             .Message = std::format("{} {}", EntityLabel(scene, check.Entity), what),
                             .Location = EntityLocationKey(scene.GetScene(), check.Entity),
                             .Document = document });
    };
    for (const DecisionAgentCheck& check : Checks.Of(scene))
    {
        if (!check.Unread.empty())
            report(check, check.Unread);
        for (const DecisionAgentLack& lack : check.Lacks)
            report(check, lack.Text);
    }
    return problems;
}

std::vector<PropertyNode> DecisionAgentChecklist::Nodes() const
{
    const DecisionAgentCheck* check = Selected();
    if (check == nullptr)
        return {};
    std::vector<PropertyNode> nodes;
    for (Row& row : RowsFor(*check))
    {
        PropertyNode& node = nodes.emplace_back(NoteProperty(std::move(row.Key), std::move(row.Label), std::move(row.Text)));
        for (Fix& fix : row.Fixes)
            node.Descriptor.Verbs.push_back(std::move(fix.Verb));
    }
    return nodes;
}

PropertyEditResult DecisionAgentChecklist::Act(std::string_view key, std::string_view verb, std::string_view choice)
{
    const DecisionAgentCheck* check = Selected();
    if (check == nullptr)
        return PropertyEditResult::Gone;
    for (const Row& row : RowsFor(*check))
        for (const Fix& fix : row.Fixes)
        {
            if (row.Key != key || fix.Verb.Id != verb)
                continue;
            const std::string_view value = fix.Verb.Choices.empty() ? std::string_view(fix.Value) : choice;
            switch (fix.Does)
            {
            case Fix::Kind::Add:   return Components.Act("components", "add", fix.Target);
            case Fix::Kind::Set:   return Components.CommitEdit(fix.Target, value);
            case Fix::Kind::Grant: return Components.Act(fix.Target, "grant", value);
            }
        }
    return PropertyEditResult::Gone;
}

std::vector<DecisionAgentChecklist::Row> DecisionAgentChecklist::RowsFor(const DecisionAgentCheck& check) const
{
    if (check.Profile.empty())
        return { { .Key = "profile", .Label = "Profile", .Text = "None is chosen, so it decides nothing." } };
    std::vector<Row> rows;
    if (!check.Unread.empty())
        rows.push_back({ .Key = "profile", .Label = "Profile", .Text = AsSentence(check.Unread) });
    for (const DecisionAgentLack& lack : check.Lacks)
        rows.push_back(RowFor(check, lack));
    if (rows.empty())
        rows.push_back({ .Key = "nothing", .Label = "Nothing", .Text = "It has all that its decision profile uses." });
    if (std::optional<Row> movement = MovementRow(check.Entity))
        rows.push_back(std::move(*movement));
    return rows;
}

DecisionAgentChecklist::Row DecisionAgentChecklist::RowFor(const DecisionAgentCheck& check,
                                                           const DecisionAgentLack& lack) const
{
    const std::string text = AsSentence(lack.Text);
    switch (lack.Kind)
    {
    case DecisionAgentLackKind::Senses:
    {
        std::vector<Fix> fixes = Adding(ResolveComponentTypeId<SightSensor>(), "Add Sight");
        std::ranges::move(Adding(ResolveComponentTypeId<HearingSensor>(), "Add Hearing"), std::back_inserter(fixes));
        return { .Key = "senses", .Label = "Senses", .Text = text, .Fixes = std::move(fixes) };
    }
    case DecisionAgentLackKind::SightOfHostile:
        return { .Key = "sight",
                 .Label = "Sight",
                 .Text = text,
                 .Fixes = { { .Verb = { .Id = "set", .Label = "Set" },
                              .Does = Fix::Kind::Set,
                              .Target = Components.KeyOf(ResolveComponentTypeId<SightSensor>(), "looks_for"),
                              .Value = lack.Subject } } };
    case DecisionAgentLackKind::Ability:
        return { .Key = "ability." + lack.Subject,
                 .Label = AbilityLabel(Entities(), lack.Subject),
                 .Text = text,
                 .Fixes = { { .Verb = { .Id = "set", .Label = "Grant" },
                              .Does = Fix::Kind::Grant,
                              .Target = Components.AdapterKeyOf(ResolveComponentTypeId<AbilityGrants>(), "abilities"),
                              .Value = lack.Subject } } };
    case DecisionAgentLackKind::UndefinedAbility:
        return { .Key = "ability." + lack.Subject, .Label = "Ability", .Text = text };
    case DecisionAgentLackKind::Component:
    {
        const ComponentTypeId component = MakeComponentTypeId(lack.Subject);
        return { .Key = "component." + lack.Subject,
                 .Label = ComponentLabel(component, lack.Subject),
                 .Text = text,
                 .Fixes = Adding(component) };
    }
    case DecisionAgentLackKind::BuildProfile:
    {
        Row row{ .Key = "build_profile", .Label = "Build profile", .Text = text };
        if (!BuildProfiles().empty())
            row.Fixes.push_back({ .Verb = { .Id = "set", .Label = "Choose", .Choices = BuildProfiles() },
                                  .Does = Fix::Kind::Set,
                                  .Target = Components.KeyOf(ResolveComponentTypeId<NavAgent>(), "profile") });
        return row;
    }
    case DecisionAgentLackKind::Group:
        return { .Key = "group", .Label = "Group", .Text = text, .Fixes = GroupFixes(check.Entity) };
    }
    return {};
}

std::optional<DecisionAgentChecklist::Row> DecisionAgentChecklist::MovementRow(EntityId entity) const
{
    const World& world = Entities();
    if (!world.IsRegistered<CharacterMovement>() || !world.HasComponent<CharacterMovement>(entity))
        return std::nullopt;
    const MovementTuningSource* tuning = world.TryGetIfRegistered<MovementTuningSource>(entity);
    if (tuning != nullptr && tuning->Profile.Value.IsValid())
        return std::nullopt;
    Row row{ .Key = "movement", .Label = "Movement profile", .Text = "None, so it moves as the engine's defaults say." };
    if (tuning == nullptr)
    {
        row.Fixes = Adding(ResolveComponentTypeId<MovementTuningSource>());
        return row;
    }
    if (std::vector<std::string> profiles = Documents.DataAssetPaths(kMovementProfileTypeName); !profiles.empty())
        row.Fixes.push_back({ .Verb = { .Id = "set", .Label = "Choose", .Choices = std::move(profiles) },
                              .Does = Fix::Kind::Set,
                              .Target = Components.KeyOf(ResolveComponentTypeId<MovementTuningSource>(), "profile") });
    return row;
}

std::vector<DecisionAgentChecklist::Fix> DecisionAgentChecklist::Adding(ComponentTypeId component, std::string_view label) const
{
    const IComponentSerializer* serializer = EditorSceneSerializers().FindByType(component);
    if (serializer == nullptr || !serializer->Authorable() || !serializer->IsRemovable())
        return {};
    const std::string key(serializer->JsonKey());
    return { { .Verb = { .Id = "add." + key, .Label = std::string(label) }, .Target = key } };
}

std::vector<DecisionAgentChecklist::Fix> DecisionAgentChecklist::GroupFixes(EntityId entity) const
{
    if (Entities().TryGetIfRegistered<ObservationSharing>(entity) == nullptr)
        return Adding(ResolveComponentTypeId<ObservationSharing>());
    const GameplayTagRegistry* tags = Entities().TryGetResource<GameplayTagRegistry>();
    std::vector<GameplayTagId> offered;
    for (std::uint32_t value = 1; tags != nullptr && value <= tags->Size(); ++value)
        if (tags->ProjectedBy(GameplayTagId{ value }).empty())
            offered.push_back(GameplayTagId{ value });
    if (offered.empty())
        return {};
    // The tags it carries first, as those most likely name its group.
    if (const GameplayTagContainer* held = Entities().TryGetIfRegistered<GameplayTagContainer>(entity))
        std::ranges::stable_partition(offered, [&](GameplayTagId tag) { return held->HasExact(tag); });
    std::vector<std::string> names;
    for (const GameplayTagId tag : offered)
        names.emplace_back(tags->GetName(tag));
    return { { .Verb = { .Id = "set", .Label = "Choose", .Choices = std::move(names) },
               .Does = Fix::Kind::Set,
               .Target = Components.KeyOf(ResolveComponentTypeId<ObservationSharing>(), "group") } };
}

const std::vector<std::string>& DecisionAgentChecklist::BuildProfiles() const
{
    if (BuildProfilesReadAt == Documents.Revision())
        return KnownBuildProfiles;
    BuildProfilesReadAt = Documents.Revision();
    KnownBuildProfiles.clear();
    const std::vector<std::filesystem::path>& roots = Workspace.World.FocusDocument().ContentRoots();
    if (roots.empty())
        return KnownBuildProfiles;
    if (const NavigationSettingsLookup found = FindNavigationSettings(roots.front()); found.Settings)
        for (const NavigationProfileSetting& profile : found.Settings->Profiles)
            KnownBuildProfiles.push_back(profile.Name);
    return KnownBuildProfiles;
}
