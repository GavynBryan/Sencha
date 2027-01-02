#include "PlayTarget.h"

#include "document/EditorDocument.h"
#include "document/WorldDocument.h"
#include "project/Project.h"

#include <assets/runtime/ContentRoot.h>
#include <core/assets/AssetPath.h>
#include <zone/WorldPartitionIds.h>

#include <algorithm>
#include <ranges>
#include <string_view>
#include <system_error>
#include <utility>

std::optional<PlayTarget> OpenPlayTarget(const WorldDocument& world)
{
    if (world.IsWorld())
    {
        std::filesystem::path file(std::string(world.WorldPath()));
        if (file.empty())
            return std::nullopt;
        return PlayTarget{ .Level = { .Kind = LevelKind::World, .Name = file.stem().string() },
                           .WorldFile = std::move(file),
                           .Zone = world.FocusZone() };
    }
    const std::string source = world.FocusDocument().SourceAssetPath();
    const std::filesystem::path relative(ContentRelativePath(source));
    if (source.empty() || relative.is_absolute() || relative.extension() != ".sscene")
        return std::nullopt;
    return PlayTarget{ .Level = { .Kind = LevelKind::Scene,
                                  .Name = std::filesystem::path(relative).replace_extension().generic_string() } };
}

std::vector<std::string> PlayArguments(const PlayTarget& target)
{
    if (target.Level.Kind == LevelKind::Scene)
        return { "+map", target.Level.Name };
    std::vector<std::string> arguments{ "+world", target.Level.Name };
    if (target.Zone.IsValid())
        arguments.push_back(ZoneIdToString(target.Zone));
    return arguments;
}

std::vector<std::string> ProjectLaunchFlags(const ProjectDescriptor& project)
{
    std::vector<std::string> arguments{ "--game", project.GameModulePath };
    for (const std::string& root : project.ContentRoots)
        arguments.insert(arguments.end(), { "--content-root", root });
    if (project.Id.empty())
        return arguments;
    arguments.insert(arguments.end(), { "--app-id", project.Id, "--app-name", project.Name });
    if (!project.Version.empty())
        arguments.insert(arguments.end(), { "--app-version", project.Version });
    return arguments;
}

std::optional<std::string> MissingToPlay(const ProjectDescriptor& project)
{
    if (project.GameModulePath.empty())
        return "the project names no game module";
    std::error_code ec;
    if (!std::filesystem::is_regular_file(project.GameModulePath, ec))
        return "the game module was not found at '" + project.GameModulePath + "'; build it";
    for (const std::string& root : project.ContentRoots)
        if (!ContentRootExists(root))
            return "the content root '" + root + "' was not found";
    return std::nullopt;
}

std::string PlayTargetLabel(const PlayTarget& target)
{
    return target.Level.Kind == LevelKind::World && target.Zone.IsValid()
        ? target.Level.Name + " (zone " + ZoneIdToString(target.Zone) + ")"
        : target.Level.Name;
}

void PlayTargetHistory::Note(PlayTarget target)
{
    std::erase_if(Targets, [&](const PlayTarget& known) { return known.Level == target.Level; });
    Targets.push_back(std::move(target));
}

std::optional<PlayTarget> PlayTargetHistory::Latest(const std::function<bool(const PlayTarget&)>& playable) const
{
    for (const PlayTarget& target : std::views::reverse(Targets))
        if (playable(target))
            return target;
    return std::nullopt;
}
