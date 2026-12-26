#include "PieDriver.h"

#include "project/Project.h"
#include "recording/PlayRecordingFolder.h"

#include <app/Engine.h>
#include <core/console/CVarRead.h>
#include <core/console/ConsoleRegistry.h>
#include <core/console/ConsoleService.h>
#include <core/io/FileSeries.h>
#include <core/logging/Logger.h>
#include <core/text/Slug.h>
#include <recording/PlayRecording.h>

#include <SDL3/SDL.h>

#include <filesystem>
#include <optional>
#include <span>
#include <system_error>

namespace
{
constexpr std::string_view kHostPortCVar = "editor.pie.host_port";
constexpr std::int64_t kDefaultHostPort = 27500;
constexpr std::string_view kRecordCVar = "editor.pie.record";
} // namespace

PieDriver::PieDriver(Engine& engine, ProjectDescriptor* project)
    : Engine_(engine)
    , Project_(project)
{
}

bool PieDriver::CanLaunch(std::string& error)
{
    if (Project_ == nullptr)
    {
        error = "no project is open";
        return false;
    }
    if (IsPlaying())
    {
        error = "a play session is already running";
        return false;
    }
    // fork/exec cannot report a missing host binary or game module, only a child
    // dead at exit 127. The module resolves as the child will, from the project.
    std::error_code ec;
    if (const std::string app = ResolveHostAppPath(); !std::filesystem::exists(app, ec))
    {
        error = "the game host was not found at '" + app + "'; build the 'app' target";
        return false;
    }
    const std::filesystem::path modulePath =
        std::filesystem::path(Project_->GameModulePath).is_absolute()
            ? std::filesystem::path(Project_->GameModulePath)
            : std::filesystem::path(Project_->Directory) / Project_->GameModulePath;
    if (!std::filesystem::exists(modulePath, ec))
    {
        error = "the game module was not found at '" + modulePath.generic_string() + "'; build it";
        return false;
    }
    return true;
}

bool PieDriver::Launch(const PlayTarget& target, PlayTopology topology, std::string& error)
{
    if (!CanLaunch(error))
        return false;
    Logger& log = Engine_.Logging().GetLogger<PieDriver>();
    const std::string app = ResolveHostAppPath();
    std::vector<std::string> startupArgs = PlayArguments(target);
    // First, so that what the level does as it starts is in it. A word after a command is that command's.
    const FileSeries recordings{ .Directory = PlayRecordingFolder(Engine_.Config(), Project_->Name),
                                 .Name = SlugOf(PlayTargetLabel(target)),
                                 .Extension = std::string(kPlayRecordingExtension) };
    const std::optional<std::filesystem::path> recording = NextRecording(recordings);
    if (recording)
        startupArgs.insert(startupArgs.begin(), { "+recording.start", recording->string() });
    const bool isHosted = topology == PlayTopology::Hosted;
    if (!(isHosted ? LaunchHosted(app, startupArgs, error) : LaunchAlone(app, startupArgs, error)))
        return false;
    if (recording)
        DeleteOldestOf(recordings, *recording);
    log.Info("play: {}session started ({})", isHosted ? "hosted " : "", PlayTargetLabel(target));
    return true;
}

bool PieDriver::LaunchAlone(const std::string& app, const std::vector<std::string>& startupArgs, std::string& error)
{
    // CWD is the project directory: the game resolves its content roots
    // ("assets", "assets/.cooked") relative to it, exactly as a shipped game.
    std::string commandLine;
    for (const std::string& arg : startupArgs)
        commandLine += " " + arg;
    Engine_.Logging().GetLogger<PieDriver>().Info("play: {} --game {}{} (cwd {})", app, Project_->GameModulePath,
                                                  commandLine, Project_->Directory);
    return Pie.Launch(app, Project_->GameModulePath, Project_->Directory, startupArgs, &error);
}

std::optional<std::filesystem::path> PieDriver::NextRecording(const FileSeries& recordings)
{
    if (recordings.Directory.empty() || !ReadCVarBool(&Engine_.Console().Registry(), kRecordCVar, true))
        return std::nullopt;
    std::string error;
    std::optional<std::filesystem::path> file = NextFileOf(recordings, ++Launches, error);
    if (!file)
        Engine_.Logging().GetLogger<PieDriver>().Warn("play: not recorded: {}", error);
    return file;
}

bool PieDriver::LaunchHosted(const std::string& app, const std::vector<std::string>& startupArgs,
                             std::string& error)
{
    const std::string port =
        std::to_string(ReadCVarInt(&Engine_.Console().Registry(), kHostPortCVar, kDefaultHostPort));

    // The authority: the same content, no window, nobody playing in it. Its
    // output goes to the terminal the editor was started from, which is where
    // a server's log belongs.
    std::vector<std::string> hostArgs = startupArgs;
    hostArgs.push_back("--headless");
    hostArgs.push_back("+host");
    hostArgs.push_back(port);
    if (!HostPie.Launch(app, Project_->GameModulePath, Project_->Directory, hostArgs, &error))
    {
        error = "host " + error;
        return false;
    }

    // The player: no map of its own. It is told which world to load by the
    // authority when it is admitted, which is the same path a client run from
    // a bundle takes.
    const std::vector<std::string> clientArgs{ "+connect", "127.0.0.1:" + port };
    if (!Pie.Launch(app, Project_->GameModulePath, Project_->Directory, clientArgs, &error))
    {
        HostPie.Stop();
        error = "client " + error;
        return false;
    }
    return true;
}

void PieDriver::Stop()
{
    // Client first, so the authority observes a peer leaving rather than
    // losing the socket underneath it -- which is also the path worth
    // exercising every time someone stops a test session.
    Pie.Stop();
    HostPie.Stop();
}

bool PieDriver::IsPlaying()
{
    Logger& log = Engine_.Logging().GetLogger<PieDriver>();

    const bool clientRunning = Pie.IsRunning();
    const bool hostRunning = HostPie.IsRunning();

    if (std::optional<std::string> report = Pie.TakeExitReport())
        log.Error("play: " + *report);
    if (std::optional<std::string> report = HostPie.TakeExitReport())
        log.Error("play: host " + *report);

    // A hosted session whose authority died leaves a client connected to
    // nothing; stopping the survivor keeps "playing" from meaning half a
    // session.
    if (hostRunning && !clientRunning)
        HostPie.Stop();

    return clientRunning || hostRunning;
}

std::string PieDriver::ResolveHostAppPath() const
{
    const char* base = SDL_GetBasePath();
    if (base == nullptr)
        return "app";

    // weakly_canonical drops SDL's trailing slash so parent_path is the real parent.
    const std::filesystem::path baseDir = std::filesystem::weakly_canonical(base);

    // Installed SDK: app sits beside the editor (bin/app, bin/kyusu).
    std::filesystem::path candidate = baseDir / "app";
    if (std::filesystem::exists(candidate))
        return candidate.string();

    // Build tree: the editor is build/editor/kyusu/, app is build/app/.
    candidate = baseDir.parent_path().parent_path() / "app" / "app";
    if (std::filesystem::exists(candidate))
        return candidate.string();

    return (baseDir / "app").string();
}

void PieDriver::RegisterCommands(ConsoleRegistry& registry, std::string_view commandOwner)
{
    registry.RegisterCVar({
        .Name = std::string(kHostPortCVar),
        .Owner = "editor",
        .Type = CVarType::Int,
        .DefaultValue = kDefaultHostPort,
        .CurrentValue = kDefaultHostPort,
        .Flags = CVarFlags::Archive,
        .Help = "UDP port a hosted play session's authority binds.",
        .Source = { "editor" },
        .Min = 1.0,
        .Max = 65535.0,
    });

    registry.RegisterCVar({
        .Name = std::string(kRecordCVar),
        .Owner = "editor",
        .Type = CVarType::Bool,
        .DefaultValue = true,
        .CurrentValue = true,
        .Flags = CVarFlags::Archive,
        .Help = "Record what logic graphs and abilities do in each play session, for Kairo to play back. The ten "
                "newest of each level are kept.",
        .Source = { "editor" },
    });

    ConsoleCommandMetadata stop;
    stop.Name = "stop";
    stop.Owner = std::string(commandOwner);
    stop.Usage = "stop";
    stop.Help = "Stop the running PIE session.";
    stop.Callback = [this](ConsoleExecutionContext&, std::span<const std::string>) {
        ConsoleResult result;
        // Either half counts: a hosted session whose client has already been
        // closed still leaves an authority to shut down.
        if (!IsPlaying())
        {
            result.Info("no play session running");
            return result;
        }
        Stop();
        result.Info("stopped play session");
        return result;
    };
    registry.RegisterCommand(std::move(stop));

    ConsoleCommandMetadata project;
    project.Name = "project";
    project.Owner = std::string(commandOwner);
    project.Usage = "project <info|save|new <dir> [name]>";
    project.Help = "Inspect, save, or create a project descriptor (.senchaproj).";
    project.Callback = [this](ConsoleExecutionContext&, std::span<const std::string> args) {
        ConsoleResult result;
        const std::string verb = args.empty() ? "info" : args.front();
        if (verb == "info")
        {
            if (Project_ == nullptr)
                result.Info("no project open (set SENCHA_PROJECT)");
            else
                result.Info("project '" + Project_->Name + "' @ " + Project_->Directory);
        }
        else if (verb == "save")
        {
            if (Project_ == nullptr)
            {
                result.Error("no project open");
                return result;
            }
            std::string error;
            const std::string path =
                (std::filesystem::path(Project_->Directory) / "project.senchaproj").string();
            if (!Project_->Save(path, &error))
                result.Error("save failed: " + error);
            else
                result.Info("saved " + path);
        }
        else if (verb == "new")
        {
            if (args.size() < 2)
            {
                result.Error("usage: project new <dir> [name]");
                return result;
            }
            ProjectDescriptor created;
            std::string error;
            const std::string name = args.size() >= 3 ? args[2] : std::string{};
            if (!ProjectDescriptor::Create(args[1], name, created, &error))
                result.Error("create failed: " + error);
            else
                result.Info("created project at " + created.Directory);
        }
        else
        {
            result.Error("unknown verb '" + verb + "'");
        }
        return result;
    };
    registry.RegisterCommand(std::move(project));
}
