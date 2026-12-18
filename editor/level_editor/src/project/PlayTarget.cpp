#include "PlayTarget.h"

#include "document/EditorDocument.h"
#include "document/WorldDocument.h"

#include <core/assets/AssetPath.h>
#include <zone/WorldPartitionIds.h>

#include <algorithm>
#include <ranges>
#include <string_view>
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
