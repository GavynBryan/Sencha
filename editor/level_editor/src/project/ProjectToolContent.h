#pragma once

#include "project/ModuleComponents.h"

#include <app/GameModuleLoader.h>
#include <assets/runtime/RuntimeAssets.h>
#include <render/MaterialShaderCatalog.h>

#include <memory>
#include <string>

class LoggingProvider;
struct ProjectDescriptor;

// A project's game module and its content, for a tool with no window and no Engine. The module stays loaded until the
// process ends: whatever is made from this holds its types.
class ProjectToolContent
{
public:
    // Null, with why, when the project has a module that does not load.
    [[nodiscard]] static std::unique_ptr<ProjectToolContent> Load(const ProjectDescriptor& project,
                                                                  LoggingProvider& logging, std::string& error);

    // The engine's content and the project's over it. False when some of it did not; the log says what.
    [[nodiscard]] bool Mount();

    // Null for a project without one.
    [[nodiscard]] Game* Module() const { return Loaded.Instance; }
    [[nodiscard]] RuntimeAssets& Assets() { return Content; }

private:
    ProjectToolContent(const ProjectDescriptor& project, LoggingProvider& logging, LoadedModule module);

    const ProjectDescriptor& Project;
    LoggingProvider& Logging;
    LoadedModule Loaded;
    // Lent to every scene loaded while this is held.
    ModuleComponents Components;
    MaterialShaderCatalog Shaders;
    RuntimeAssets Content;
};
