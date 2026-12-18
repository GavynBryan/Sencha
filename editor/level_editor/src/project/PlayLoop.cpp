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

    std::string CookReadout(const CookSession::Status& status)
    {
        std::string text = status.ProfileName;
        if (status.UnitCount > 1)
            text += " " + std::to_string(status.UnitNumber) + " of " + std::to_string(status.UnitCount) + ", "
                + status.UnitName;
        if (!status.StepName.empty())
            text += ": " + status.StepName;
        if (status.TotalSteps > 0)
            text += " (" + std::to_string(status.CompletedSteps) + "/" + std::to_string(status.TotalSteps) + ")";
        return text;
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
    Pending.reset();
    StoppedBy = Problem{ .Severity = severity, .Message = "Play stopped: " + std::move(why) };
    return false;
}

void PlayLoop::Forget()
{
    StoppedBy.reset();
    Failed.clear();
}

bool PlayLoop::Play(PlayTopology topology, std::string_view profileId, std::string_view map)
{
    if (Pending)
        return false;
    Forget();
    if (Project_ == nullptr)
        return Stop(ProblemSeverity::Error, "no project is open");
    if (Cook.IsActive())
        return Stop(ProblemSeverity::Warning, "a cook is running; wait for it or cancel it");
    std::string why;
    if (!Host.CanLaunch(why) || !Cook.SaveSources(why))
        return Stop(ProblemSeverity::Error, std::move(why));

    NoteOpen();
    (void)RefreshScenes();
    std::optional<PlayTarget> target = Choose(map, why);
    if (!target)
        return Stop(ProblemSeverity::Error, std::move(why));
    Pending = PendingPlay{ .Target = std::move(*target), .Topology = topology, .ProfileId = std::string(profileId) };
    return StartCook();
}

bool PlayLoop::RefreshScenes()
{
    const std::vector<std::filesystem::path> roots(Project_->ContentRoots.begin(), Project_->ContentRoots.end());
    return Scenes.Refresh(ProjectAssets(*Project_), roots);
}

CookList PlayLoop::ListFor(const PlayTarget& target) const
{
    CookList list;
    if (target.Level.Kind == LevelKind::World)
        list.World = target.WorldFile;
    else
        list.Level = ScenePathOf(target);
    for (const std::string& scene : Scenes.Paths())
        if (scene != list.Level)
            list.Scenes.push_back(scene);
    return list;
}

bool PlayLoop::StartCook()
{
    if (!Cook.StartList(ListFor(Pending->Target), Pending->ProfileId,
                        [this](CookOutcome outcome) { Cooked(outcome); }))
        return Stop(ProblemSeverity::Error, Cook.GetStatus().LastError);
    return !StoppedBy;
}

void PlayLoop::Cooked(CookOutcome outcome)
{
    if (outcome == CookOutcome::Cancelled)
    {
        (void)Stop(ProblemSeverity::Warning, "its cook was cancelled");
        return;
    }
    if (ReportFailures())
        return;
    // What was saved or changed while the cook ran is cooked before the game
    // reads it; the second run finds the rest up to date.
    if (!Pending->Rerun && RefreshScenes())
    {
        Pending->Rerun = true;
        (void)StartCook();
        return;
    }
    Launch();
}

bool PlayLoop::StopsPlay(const std::string& unit) const
{
    const std::string scene = AssetPathOf(unit);
    return !Scenes.IsPrefab(scene) || Scenes.IsNamed(scene);
}

bool PlayLoop::ReportFailures()
{
    Failed.clear();
    std::string stopping;
    for (const CookSession::Failure& failure : Cook.Failures())
    {
        const bool stops = StopsPlay(failure.Unit);
        Failed.push_back({ .Severity = stops ? ProblemSeverity::Error : ProblemSeverity::Warning,
                           .Message = "'" + failure.Unit + "' did not cook: " + failure.Reason
                               + (stops ? "" : ". Nothing names this prefab, so Play went on without it") });
        if (stops)
            stopping += (stopping.empty() ? "'" : ", '") + failure.Unit + "'";
    }
    if (stopping.empty())
        return false;
    (void)Stop(ProblemSeverity::Error, "its cook failed for " + stopping + "; the problem list says why");
    return true;
}

void PlayLoop::Launch()
{
    const PendingPlay play = std::move(*Pending);
    Pending.reset();
    StoppedBy.reset();
    std::string why;
    if (!Host.Launch(play.Target, play.Topology, why))
    {
        (void)Stop(ProblemSeverity::Error, std::move(why));
        return;
    }
    History.Note(play.Target);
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
    if (!Pending)
        Forget();
}

void PlayLoop::Update()
{
    NoteOpen();
    if (!Pending && StoppedBy && Cook.IsActive())
        StoppedBy.reset();
}

WorkspaceTransportFacet PlayLoop::TransportFacet(bool playing) const
{
    if (playing)
        return { .State = TransportState::Playing };
    const CookSession::Status status = Cook.GetStatus();
    if (status.Active)
        return { .State = TransportState::Cooking, .Readout = (IsPreparing() ? "Play: " : "") + CookReadout(status) };
    if (StoppedBy)
        return { .State = StoppedBy->Severity == ProblemSeverity::Error ? TransportState::Failed : TransportState::Idle,
                 .Readout = StoppedBy->Message };
    if (!Failed.empty())
        return { .State = TransportState::Idle, .Readout = Failed.front().Message };
    if (!status.LastError.empty())
        return { .State = TransportState::Failed, .Readout = status.LastError };
    return { .State = TransportState::Idle };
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
            if (IsPreparing())
                result.Error("a play is waiting on its cook; cancel the cook to play something else");
            else if (!Play(topology, profileId(), args.empty() ? std::string_view{} : std::string_view(args.front())))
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
