#include "commands/CommandStack.h"
#include "document/DocumentSerialization.h"
#include "document/WorldDocument.h"
#include "operations/EditorOperations.h"
#include "operations/LevelOperations.h"
#include "operations/LevelTarget.h"
#include "operations/OperationReference.h"
#include "operations/OperationScript.h"
#include "operations/ViewOperations.h"
#include "operations/WorldZones.h"
#include "operations/WorldQueries.h"
#include "ProjectSceneUpgrade.h"
#include "project/Project.h"
#include "workspace/EditorWorkspace.h"

#include <core/logging/ConsoleLogSink.h>
#include <core/logging/LoggingProvider.h>
#include <zone/WorldPartitionIds.h>
#include <zone/WorldPartitionManifest.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace
{
    constexpr int kAnswersHadErrors = 1;
    constexpr int kCouldNotStart = 2;

    constexpr std::string_view kUsage =
        "usage: kyusu_batch [--project <file.senchaproj>] (--level <file.sscene> | "
        "--world <file.sworld> [--zone <id or name>]) [--script <file>]\n"
        "       kyusu_batch --reference\n"
        "       kyusu_batch --project <directory> (--upgrade-scenes | --check-scenes)\n"
        "Runs one editor operation per line of the script (stdin without --script) and "
        "writes one line of JSON per answer to stdout. --reference prints every operation "
        "as markdown instead. --upgrade-scenes rewrites every scene source beneath the "
        "directory at the current format; --check-scenes lists those that are not and "
        "fails if there is one.\n";

    struct Options
    {
        std::string Project;
        std::string Level;
        std::string World;
        std::string Zone;
        std::string Script;
        bool        Reference = false;
        std::optional<ProjectSceneUpgradeMode> SceneUpgrade;
    };

    bool ParseOptions(int argc, char** argv, Options& options)
    {
        for (int index = 1; index < argc; ++index)
        {
            const std::string_view flag = argv[index];
            if (flag == "--reference")
            {
                options.Reference = true;
                continue;
            }
            if (flag == "--upgrade-scenes" || flag == "--check-scenes")
            {
                if (options.SceneUpgrade.has_value())
                    return false;
                options.SceneUpgrade =
                    flag == "--upgrade-scenes" ? ProjectSceneUpgradeMode::Write : ProjectSceneUpgradeMode::Check;
                continue;
            }
            if (index + 1 >= argc)
                return false;
            const std::string value = argv[++index];
            if (flag == "--project")
                options.Project = value;
            else if (flag == "--level")
                options.Level = value;
            else if (flag == "--world")
                options.World = value;
            else if (flag == "--zone")
                options.Zone = value;
            else if (flag == "--script")
                options.Script = value;
            else
                return false;
        }
        if (options.SceneUpgrade.has_value())
            return !options.Project.empty() && !options.Reference && options.Level.empty() && options.World.empty()
                && options.Zone.empty() && options.Script.empty();
        if (options.Reference)
            return options.Level.empty() && options.World.empty() && options.Script.empty();
        return options.Level.empty() != options.World.empty()
            && (options.Zone.empty() || !options.World.empty());
    }

    bool RegisterOperations(WorldDocument& world, LevelTarget& level, EditorOperations& operations)
    {
        std::vector<std::string> errors;
        if (operations.Register("level", LevelOperations(level, operations), errors)
            && operations.Register("world", WorldOperations(world), errors))
            return true;
        for (const std::string& error : errors)
            std::fprintf(stderr, "kyusu_batch: %s\n", error.c_str());
        return false;
    }
}

int main(int argc, char** argv)
{
    Options options;
    if (!ParseOptions(argc, argv, options))
    {
        std::fputs(kUsage.data(), stderr);
        return kCouldNotStart;
    }

    if (options.SceneUpgrade.has_value())
    {
        std::filesystem::path root(options.Project);
        if (std::filesystem::is_regular_file(root))
            root = root.parent_path();
        if (!std::filesystem::is_directory(root))
        {
            std::fprintf(stderr, "kyusu_batch: '%s' is not a project directory\n", options.Project.c_str());
            return kCouldNotStart;
        }
        const ProjectSceneTally tally = UpgradeProjectScenes(root, *options.SceneUpgrade, std::cout);
        return tally.Refused == 0 && tally.Old == 0 ? 0 : kAnswersHadErrors;
    }

    RegisterDocumentSerializers();
    LoggingProvider logging;
    // Standard output carries the answers.
    logging.AddSink<ConsoleLogSink>(std::cerr, std::cerr);
    logging.SetMinLevel(LogLevel::Warning);
    // Answers must not depend on, or disturb, anyone's view of a world.
    WorldDocument world(logging, WorldDocument::UserState::Ignored);

    if (options.Reference)
    {
        // A workspace, so the reference also lists what only a running editor answers.
        CommandStack commands;
        EditorWorkspace workspace(logging, commands);
        EditorOperations operations;
        std::vector<std::string> errors;
        if (!RegisterOperations(workspace.World, workspace.Level, operations)
            || !operations.Register("view", ViewOperations({ workspace.World, workspace.Layout, workspace.Selection, workspace.Commands }), errors))
            return kCouldNotStart;
        std::cout << OperationReference(operations.Catalog());
        return 0;
    }

    if (!options.Project.empty())
    {
        ProjectDescriptor project;
        std::string error;
        if (!ProjectDescriptor::Load(options.Project, project, &error))
        {
            std::fprintf(stderr, "kyusu_batch: %s\n", error.c_str());
            return kCouldNotStart;
        }
        std::vector<std::filesystem::path> roots(project.ContentRoots.begin(),
                                                 project.ContentRoots.end());
        world.SetContentRoots(std::move(roots));
    }

    const std::string& opened = options.World.empty() ? options.Level : options.World;
    if (!(options.World.empty() ? world.Load(options.Level) : world.LoadWorld(options.World)))
    {
        std::fprintf(stderr, "kyusu_batch: could not open '%s'\n", opened.c_str());
        return kCouldNotStart;
    }
    if (!options.Zone.empty())
    {
        const std::optional<ZoneId> zone = ZoneNamed(world.Manifest(), options.Zone);
        if (!zone || !world.SetFocusZone(*zone))
        {
            std::fprintf(stderr, "kyusu_batch: the world has no zone '%s'\n", options.Zone.c_str());
            return kCouldNotStart;
        }
    }

    CommandStack commands;
    LevelTarget level(world, commands);
    EditorOperations operations;
    if (!RegisterOperations(world, level, operations))
        return kCouldNotStart;

    std::size_t failed = 0;
    if (options.Script.empty())
    {
        failed = RunOperationScript(std::cin, std::cout, operations);
    }
    else
    {
        std::ifstream script(options.Script);
        if (!script)
        {
            std::fprintf(stderr, "kyusu_batch: could not read '%s'\n", options.Script.c_str());
            return kCouldNotStart;
        }
        failed = RunOperationScript(script, std::cout, operations);
    }
    return failed == 0 ? 0 : kAnswersHadErrors;
}
