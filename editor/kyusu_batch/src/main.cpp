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
#include "project/ProjectCook.h"
#include "ProjectSceneUpgrade.h"
#include "project/Project.h"
#include "project/ProjectToolContent.h"
#include "rehearsal/RehearsalCheck.h"
#include "vocabulary/GameVocabulary.h"
#include "workspace/EditorWorkspace.h"

#include <core/logging/ConsoleLogSink.h>
#include <core/logging/LoggingProvider.h>
#include <zone/WorldPartitionIds.h>
#include <zone/WorldPartitionManifest.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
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
        "       kyusu_batch --project <file.senchaproj> --cook [--profile <id>] [--game <module>] [<scene or world>...]\n"
        "       kyusu_batch --project <directory> (--upgrade-scenes | --check-scenes)\n"
        "       kyusu_batch --project <file.senchaproj> --check-rehearsals [--game <module>]\n"
        "Runs one editor operation per line of the script (stdin without --script) and "
        "writes one line of JSON per answer to stdout. --reference prints every operation "
        "as markdown instead. --cook cooks what is out of date: the scenes a running game "
        "can ask for, then those named, such as levels/arena.sscene, or every world and "
        "every scene no world holds when none is. --profile names the cook profile to use "
        "instead of the project's default. --game names the game module to load instead of the "
        "project's, such as an optimised build's. --upgrade-scenes rewrites every scene source beneath the "
        "directory at the current format; --check-scenes lists those that are not and "
        "fails if there is one. --check-rehearsals runs every logic graph rehearsal the "
        "project keeps and fails if one no longer goes as it was kept.\n";

    struct Options
    {
        std::string Project;
        std::string Level;
        std::string World;
        std::string Zone;
        std::string Script;
        std::string Profile;
        std::string Game;
        bool        Reference = false;
        bool        Cook = false;
        bool        UpgradeScenes = false;
        bool        CheckScenes = false;
        bool        CheckRehearsals = false;
        std::vector<std::string> CookTargets;
    };

    struct ValueFlag
    {
        std::string_view Name;
        std::string Options::* Value;
    };
    constexpr ValueFlag kValueFlags[] = {
        { "--project", &Options::Project }, { "--level", &Options::Level },   { "--world", &Options::World },
        { "--zone", &Options::Zone },       { "--script", &Options::Script },
        { "--profile", &Options::Profile }, { "--game", &Options::Game },
    };

    struct ModeFlag
    {
        std::string_view Name;
        bool Options::* On;
    };
    constexpr ModeFlag kModeFlags[] = {
        { "--reference", &Options::Reference },
        { "--cook", &Options::Cook },
        { "--upgrade-scenes", &Options::UpgradeScenes },
        { "--check-scenes", &Options::CheckScenes },
        { "--check-rehearsals", &Options::CheckRehearsals },
    };

    bool ReadOptions(std::span<char* const> arguments, Options& options)
    {
        for (std::size_t index = 0; index < arguments.size(); ++index)
        {
            const std::string_view argument = arguments[index];
            if (const auto mode = std::ranges::find(kModeFlags, argument, &ModeFlag::Name); mode != std::end(kModeFlags))
                options.*mode->On = true;
            else if (const auto flag = std::ranges::find(kValueFlags, argument, &ValueFlag::Name);
                     flag != std::end(kValueFlags) && index + 1 < arguments.size())
                options.*flag->Value = arguments[++index];
            else if (!argument.starts_with("--"))
                options.CookTargets.emplace_back(argument);
            else
                return false;
        }
        return true;
    }

    bool LoadsGame(const Options& options)
    {
        return options.Cook || options.CheckRehearsals;
    }

    // One mode at most. A mode opens no level; with none, the level or the world is opened.
    bool AreConsistent(const Options& options)
    {
        const auto modes = std::ranges::count_if(kModeFlags, [&](const ModeFlag& mode) { return options.*mode.On; });
        const bool namesWhatToCook = !options.CookTargets.empty() || !options.Profile.empty();
        if (modes > 1 || (namesWhatToCook && !options.Cook))
            return false;
        if (!options.Game.empty() && !LoadsGame(options))
            return false;
        if (modes == 1)
            return (options.Reference || !options.Project.empty()) && options.Level.empty() && options.World.empty()
                && options.Zone.empty() && options.Script.empty();
        return options.Level.empty() != options.World.empty() && (options.Zone.empty() || !options.World.empty());
    }

    int RunSceneUpgrade(const Options& options)
    {
        std::filesystem::path root(options.Project);
        if (std::filesystem::is_regular_file(root))
            root = root.parent_path();
        if (!std::filesystem::is_directory(root))
        {
            std::fprintf(stderr, "kyusu_batch: '%s' is not a project directory\n", options.Project.c_str());
            return kCouldNotStart;
        }
        const ProjectSceneUpgradeMode mode =
            options.UpgradeScenes ? ProjectSceneUpgradeMode::Write : ProjectSceneUpgradeMode::Check;
        const ProjectSceneTally tally = UpgradeProjectScenes(root, mode, std::cout);
        return tally.Refused == 0 && tally.Old == 0 ? 0 : kAnswersHadErrors;
    }

    // No --project is no project, and not an error.
    bool LoadProjectIfNamed(const Options& options, ProjectDescriptor& project)
    {
        std::string error;
        if (!options.Project.empty() && !ProjectDescriptor::Load(options.Project, project, &error))
        {
            std::fprintf(stderr, "kyusu_batch: %s\n", error.c_str());
            return false;
        }
        if (!options.Game.empty())
            project.GameModulePath = options.Game;
        return true;
    }

    int RunCook(const Options& options, LoggingProvider& logging)
    {
        ProjectDescriptor project;
        if (!LoadProjectIfNamed(options, project))
            return kCouldNotStart;
        const std::string& profile = options.Profile.empty() ? project.DefaultCookProfile : options.Profile;
        switch (CookProject(project, options.CookTargets, profile, logging, std::cout))
        {
        case ProjectCookResult::Cooked: return 0;
        case ProjectCookResult::SceneFailed: return kAnswersHadErrors;
        case ProjectCookResult::CouldNotStart: break;
        }
        return kCouldNotStart;
    }

    int RunRehearsalCheck(const Options& options, LoggingProvider& logging)
    {
        ProjectDescriptor project;
        if (!LoadProjectIfNamed(options, project))
            return kCouldNotStart;
        std::string error;
        const std::unique_ptr<ProjectToolContent> content = ProjectToolContent::Load(project, logging, error);
        if (content == nullptr)
        {
            std::fprintf(stderr, "kyusu_batch: %s\n", error.c_str());
            return kCouldNotStart;
        }
        // What is missing says so in the rehearsals that need it.
        (void)content->Mount();
        const auto [checked, failed] =
            CheckRehearsalsIn(RehearsalFolder(project.Directory), content->Assets(),
                              GameVocabularyOf(content->Module()), std::cout);
        std::cout << checked << " checked, " << failed << " failed\n";
        return failed == 0 ? 0 : kAnswersHadErrors;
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

    int PrintReference(LoggingProvider& logging)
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
}

int main(int argc, char** argv)
{
    Options options;
    if (!ReadOptions(std::span(argv + 1, static_cast<std::size_t>(argc - 1)), options) || !AreConsistent(options))
    {
        std::fputs(kUsage.data(), stderr);
        return kCouldNotStart;
    }

    if (options.UpgradeScenes || options.CheckScenes)
        return RunSceneUpgrade(options);

    RegisterDocumentSerializers();
    LoggingProvider logging;
    // Standard output carries the answers.
    logging.AddSink<ConsoleLogSink>(std::cerr, std::cerr);
    logging.SetMinLevel(LogLevel::Warning);
    if (options.Cook)
        return RunCook(options, logging);
    if (options.CheckRehearsals)
        return RunRehearsalCheck(options, logging);
    if (options.Reference)
        return PrintReference(logging);

    // Answers must not depend on, or disturb, anyone's view of a world.
    WorldDocument world(logging, WorldDocument::UserState::Ignored);
    ProjectDescriptor project;
    if (!LoadProjectIfNamed(options, project))
        return kCouldNotStart;
    if (!project.ContentFolders().empty())
        world.SetContentRoots(project.ContentFolders());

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
