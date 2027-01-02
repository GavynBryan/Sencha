#include "app/WorkspaceKinds.h"

#include "app/LevelWorkspace.h"
#include "app/ProjectSession.h"
#include "AbilityWorkspace.h"
#include "AnimationWorkspace.h"
#include "DataWorkspace.h"
#include "DecisionWorkspace.h"
#include "KairoWorkspace.h"
#include "MaterialWorkspace.h"
#include "ParticleWorkspace.h"
#include "ProjectWorkspace.h"
#include "SubtypeEditors.h"
#include "UiPreviewWorkspace.h"
#include "authoring/AbilityDefinitionAuthoring.h"
#include "authoring/AnimationPredicateAuthoring.h"
#include "authoring/ParticleSubtypeAuthoring.h"
#include "decision/DecisionProfileData.h"
#include "logic/LogicGraphAuthoring.h"
#include "logic/LogicGraphReadings.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

std::vector<WorkspaceKind> BuildWorkspaceKinds(Engine& engine, SdlWindow& window, ProjectSession& session,
                                               ActionCatalog& actions, PromptQueue& prompts, ProblemList& problems,
                                               NoticeQueue& notices, EditorOperations& operations)
{
    std::vector<WorkspaceKind> kinds;
    // One reading of a graph for the sheets and the map of it.
    const auto graphs = std::make_shared<LogicGraphReadings>(session.Assets(), session.DataDocuments(), session.Vocabulary());
    // Every workspace that shows data documents reads them the same way.
    const DataSubtypeAuthoringSetup authorings = [graphs, &session](DataSubtypeAuthoringRegistry& registry) {
        RegisterBuiltInSubtypeAuthoring(registry);
        (void)registry.Register(CreateLogicGraphAuthoring(*graphs));
        (void)registry.Register(CreateAbilityDefinitionAuthoring(session.Vocabulary()));
        RegisterAnimationSubtypeAuthoring(registry);
        RegisterParticleSubtypeAuthoring(registry);
    };
    kinds.push_back(WorkspaceKind{
        .Id = "level",
        .DisplayName = "Level",
        // A level can be authored without a project; its materials then come
        // from beside the level file.
        .RequiresProject = false,
        .Create = [&engine, &window, &session, &actions, &prompts, &problems, &notices, &operations] {
            return std::make_unique<LevelWorkspace>(engine, window, session.Project(), session.Module(),
                                                    session.Materials(), session.Documents(), session.DataDocuments(),
                                                    session.Files(), actions, prompts, problems, notices,
                                                    session.Pictures(), operations);
        },
        .Opens = { { ".sscene" }, { ".sworld" } },
        .Creates = { NewLevelAction(), NewWorldAction() },
        .CreatesFrom = { { "New Prefab From", { ".sscene" } } },
    });
    kinds.push_back(WorkspaceKind{
        .Id = "materials",
        .DisplayName = "Materials",
        .Create = [&engine, &session, &prompts, &actions, &problems] {
            return std::make_unique<MaterialWorkspace>(engine, session.Project(), session.Materials(),
                                                       session.Documents(), session.Files(), session.Sources(),
                                                       prompts, actions, problems, session.Pictures());
        },
        .Opens = { { ".smat" }, { ".png" } },
        .Creates = { NewMaterialAction() },
    });
    kinds.push_back(WorkspaceKind{
        .Id = "data",
        .DisplayName = "Data",
        .Create = [&engine, &session, &prompts, &actions, &problems, authorings] {
            return std::make_unique<DataWorkspace>(engine, *session.Project(), session.Documents(),
                                                   session.DataDocuments(), session.Files(), prompts, actions,
                                                   problems, authorings);
        },
        .Opens = { { ".sdata" } },
        .Creates = { NewDataAssetAction() },
    });
    kinds.push_back(WorkspaceKind{
        .Id = "animation",
        .DisplayName = "Animation",
        .Create = [&engine, &session, &prompts, &actions, &problems, authorings] {
            return std::make_unique<AnimationWorkspace>(engine, *session.Project(), session.Module(),
                                                        session.Documents(), session.DataDocuments(), session.Files(),
                                                        prompts, actions, problems, authorings);
        },
        .Opens = { { ".sdata", "animation.rig" } },
        .Creates = { NewRigAction() },
    });
    kinds.push_back(WorkspaceKind{
        .Id = "ability",
        .DisplayName = "Abilities",
        .Create = [&engine, &session, &prompts, &actions, &problems, authorings] {
            return std::make_unique<AbilityWorkspace>(engine, *session.Project(), session.Module(), session.Vocabulary(),
                                                      session.Documents(), session.DataDocuments(), session.Files(),
                                                      prompts, actions, problems, authorings);
        },
        .Opens = { { ".sdata", "ability.definition" } },
        .Creates = { NewAbilityAction() },
    });
    kinds.push_back(WorkspaceKind{
        .Id = "logic",
        // The name designers know logic graphs by.
        .DisplayName = "Kairo",
        .Create = [&engine, &session, &prompts, &actions, &problems, authorings, graphs] {
            return std::make_unique<KairoWorkspace>(engine, *session.Project(), session.Module(), *graphs,
                                                    session.Documents(), session.DataDocuments(), session.Files(),
                                                    prompts, actions, problems, authorings);
        },
        .Opens = { { ".sdata", "logic.graph" } },
        .Creates = { NewLogicGraphAction() },
    });
    // A game has a type of its own for what its agents decide with, which its module has registered by now.
    std::vector<ContentKind> behaviors;
    for (std::string& type : DecisionProfileTypes(session.Assets().DataSchemas))
        behaviors.push_back({ ".sdata", std::move(type) });
    kinds.push_back(WorkspaceKind{
        .Id = "decision",
        // The name designers know the decision profile workspace by.
        .DisplayName = "Behavior",
        .Create = [&engine, &session, &prompts, &actions, &problems, authorings] {
            return std::make_unique<DecisionWorkspace>(engine, *session.Project(), session.Vocabulary(),
                                                       session.Documents(), session.DataDocuments(), session.Files(),
                                                       prompts, actions, problems, authorings);
        },
        .Opens = std::move(behaviors),
    });
    kinds.push_back(WorkspaceKind{
        .Id = "particles",
        // The name designers know the particle workspace by.
        .DisplayName = "Hoshi",
        .Create = [&engine, &session, &prompts, &actions, &problems, authorings] {
            return std::make_unique<ParticleWorkspace>(engine, *session.Project(), session.Documents(),
                                                       session.DataDocuments(), session.Files(), prompts, actions,
                                                       problems, authorings);
        },
        .Opens = { { ".sdata", "particle.effect" } },
        .Creates = { NewParticleEffectAction() },
    });
    kinds.push_back(WorkspaceKind{
        .Id = "ui_preview",
        .DisplayName = "UI Preview",
        // The engine's and the editor's own documents are there without one.
        .RequiresProject = false,
        .Create = [&engine, &session, &prompts, &actions, &problems, &notices] {
            return std::make_unique<UiPreviewWorkspace>(engine, session.Project(), session.Vocabulary(),
                                                        session.Documents(), session.Sources(), prompts, actions,
                                                        problems, notices);
        },
        .Opens = { { ".rml" } },
    });
    kinds.push_back(WorkspaceKind{
        .Id = "project",
        .DisplayName = "Project",
        .RequiresProject = false,
        .Create = [&engine, &window, &actions] {
            return std::make_unique<ProjectWorkspace>(engine, window, actions, "kyusu");
        },
    });
    return kinds;
}
