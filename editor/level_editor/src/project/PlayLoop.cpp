#include "PlayLoop.h"

#include "document/EditorDocument.h"
#include "document/WorldDocument.h"
#include "project/Project.h"

#include <core/assets/AssetPath.h>
#include <core/console/ConsoleRegistry.h>
#include <core/console/ConsoleTypes.h>
#include <core/logging/Logger.h>
#include <core/logging/LoggingProvider.h>

#include <algorithm>
#include <filesystem>
#include <span>
#include <utility>

namespace
{
    std::filesystem::path ProjectAssets(const ProjectDescriptor& project)
    {
        return std::filesystem::path(project.Directory) / "assets";
    }

    std::string ScenePathOf(const PlayTarget& target)
    {
        return AssetPathOf(target.Level.Name + ".sscene");
    }
}

PlayLoop::PlayLoop(LoggingProvider& logging, CookSession& cook, const WorldDocument& world,
                   const ProjectDescriptor* project, PlayHost host)
    : Logging(logging)
    , Cook(cook)
    , World_(world)
    , Project_(project)
    , Host(std::move(host))
{
}

bool PlayLoop::Stop(ProblemSeverity severity, std::string why)
{
    Logger& log = Logging.GetLogger<PlayLoop>();
    if (severity == ProblemSeverity::Error)
        log.Error("play: {}", why);
    else
        log.Warn("play: {}", why);
    StoppedBy = Problem{ .Severity = severity, .Message = "Play stopped: " + std::move(why) };
    return false;
}

bool PlayLoop::Play(PlayTopology topology, std::string_view profileId, std::string_view map)
{
    StoppedBy.reset();
    if (Project_ == nullptr)
        return Stop(ProblemSeverity::Error, "no project is open");
    if (Cook.IsActive())
        return Stop(ProblemSeverity::Warning, "a cook is running; wait for it or cancel it");
    std::string why;
    if (!Host.CanLaunch(why))
        return Stop(ProblemSeverity::Error, std::move(why));
    if (!Host.Save(why))
        return Stop(ProblemSeverity::Error, std::move(why));

    NoteOpen();
    Scenes.Refresh(ProjectAssets(*Project_), std::vector<std::filesystem::path>(Project_->ContentRoots.begin(),
                                                                                Project_->ContentRoots.end()));
    const std::optional<PlayTarget> target = Choose(map, why);
    if (!target)
        return Stop(ProblemSeverity::Error, std::move(why));

    CookList list;
    if (target->Level.Kind == LevelKind::World)
        list.World = target->WorldFile;
    else
        list.Level = ScenePathOf(*target);
    for (const std::string& scene : Scenes.Paths())
        if (scene != list.Level)
            list.Scenes.push_back(scene);

    const std::weak_ptr<bool> alive = Alive;
    Preparing = true;
    if (!Cook.StartList(list, profileId, [this, alive, target = *target, topology](CookOutcome outcome) {
            if (!alive.expired())
                Cooked(outcome, target, topology);
        }))
    {
        Preparing = false;
        return Stop(ProblemSeverity::Error, Cook.GetStatus().LastError);
    }
    return !StoppedBy;
}

void PlayLoop::Cooked(CookOutcome outcome, const PlayTarget& target, PlayTopology topology)
{
    Preparing = false;
    if (outcome == CookOutcome::Cancelled)
    {
        (void)Stop(ProblemSeverity::Warning, "its cook was cancelled");
        return;
    }
    if (outcome == CookOutcome::Failed)
    {
        (void)Stop(ProblemSeverity::Error, "its cook failed: " + Cook.GetStatus().LastError);
        return;
    }
    std::string why;
    if (!Host.Launch(target, topology, why))
    {
        (void)Stop(ProblemSeverity::Error, std::move(why));
        return;
    }
    History.Note(target);
}

std::optional<PlayTarget> PlayLoop::Choose(std::string_view map, std::string& why)
{
    if (!map.empty())
    {
        PlayTarget named{ .Level = { .Kind = LevelKind::Scene, .Name = std::string(map) } };
        if (IsPlayable(named))
            return named;
        why = Scenes.IsPrefab(ScenePathOf(named)) ? "'" + named.Level.Name + "' is a prefab; name a level to play"
                                                  : "the project has no level '" + named.Level.Name + "'";
        return std::nullopt;
    }
    if (Open && IsPlayable(*Open))
        return Open;
    if (std::optional<PlayTarget> latest =
            History.Latest([this](const PlayTarget& target) { return IsPlayable(target); }))
        return latest;
    why = Open ? "'" + Open->Level.Name + "' is a prefab, and no level or world has been open since Kyusu started; "
                 "open the one to play and Play keeps to it while you edit prefabs"
               : "no level or world is open; open the one to play";
    return std::nullopt;
}

bool PlayLoop::IsPlayable(const PlayTarget& target) const
{
    std::error_code ec;
    if (target.Level.Kind == LevelKind::World)
        return std::filesystem::is_regular_file(target.WorldFile, ec);
    return !Scenes.IsPrefab(ScenePathOf(target))
        && std::filesystem::is_regular_file(ProjectAssets(*Project_) / (target.Level.Name + ".sscene"), ec);
}

void PlayLoop::NoteOpen()
{
    std::optional<PlayTarget> open = OpenPlayTarget(World_);
    const bool same = open.has_value() == Open.has_value()
        && (!open || (open->Level == Open->Level && open->Zone == Open->Zone));
    Open = std::move(open);
    if (same)
        return;
    if (Open)
        History.Note(*Open);
    if (!Preparing)
        StoppedBy.reset();
}

void PlayLoop::Update()
{
    NoteOpen();
    if (!Preparing && StoppedBy && Cook.IsActive())
        StoppedBy.reset();
}

void PlayLoop::RegisterCommands(ConsoleRegistry& registry, std::string_view commandOwner,
                                std::function<std::string()> profileId)
{
    const auto registerPlay = [&](const char* name, PlayTopology topology, const char* help) {
        ConsoleCommandMetadata command;
        command.Name = name;
        command.Owner = std::string(commandOwner);
        command.Usage = std::string(name) + " [map]";
        command.Help = help;
        command.Callback = [this, topology, profileId](ConsoleExecutionContext&, std::span<const std::string> args) {
            ConsoleResult result;
            if (!Play(topology, profileId(), args.empty() ? std::string_view{} : std::string_view(args.front())))
                result.Error(StoppedBy->Message);
            else
                result.Info("cooking what changed, then playing");
            return result;
        };
        registry.RegisterCommand(std::move(command));
    };
    registerPlay("play", PlayTopology::Alone,
                 "Save, cook what changed and launch the project in the app host; "
                 "map defaults to the level or world open or last played.");
    registerPlay("playserver", PlayTopology::Hosted,
                 "Save, cook what changed and launch the project as a dedicated host plus a client joined to it; "
                 "map defaults to the level or world open or last played.");
}
