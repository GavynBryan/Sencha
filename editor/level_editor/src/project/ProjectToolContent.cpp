#include "project/ProjectToolContent.h"

#include "document/DocumentSerialization.h"
#include "document/LevelConventions.h"
#include "project/Project.h"
#include "project/ProjectContentMount.h"

#include <app/Game.h>
#include <app/GameDataAssets.h>
#include <render/EngineMaterialShaders.h>

#include <format>

std::unique_ptr<ProjectToolContent> ProjectToolContent::Load(const ProjectDescriptor& project, LoggingProvider& logging,
                                                             std::string& error)
{
    LoadedModule module;
    if (!project.GameModulePath.empty())
    {
        std::string why;
        module = GameModuleLoader{}.Load(project.GameModulePath, &why);
        if (!module.IsValid())
        {
            error = std::format("could not load the game module '{}': {}", project.GameModulePath, why);
            return nullptr;
        }
    }
    return std::unique_ptr<ProjectToolContent>(new ProjectToolContent(project, logging, module));
}

ProjectToolContent::ProjectToolContent(const ProjectDescriptor& project, LoggingProvider& logging, LoadedModule module)
    : Project(project)
    , Logging(logging)
    , Loaded(module)
    , Components(module.Instance)
    , Content(logging, EditorSceneSerializers(), RuntimeAssets::ReferenceOnly{})
{
    RegisterEngineMaterialShaders(Shaders);
    Content.Materials.UseShaders(Shaders);
    RegisterLevelConventionsData(Content.DataTypes, Content.DataSchemas);
    if (Loaded.Instance == nullptr)
        return;
    RegisterGameDataAssets(*Loaded.Instance, Content);
    Loaded.Instance->OnRegisterMaterialShaders(Shaders);
}

bool ProjectToolContent::Mount()
{
    return MountEngineAndProjectContent(Project, Content, Logging);
}
