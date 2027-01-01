#pragma once

#include "PieSession.h"
#include "PlayTarget.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class Engine;
class ConsoleRegistry;
struct FileSeries;
struct ProjectDescriptor;

// Launches and stops an out-of-process play session against what is already
// cooked. What to cook and launch is PlayLoop's to decide.
class PieDriver
{
public:
    PieDriver(Engine& engine, ProjectDescriptor* project);

    // Whether a session could start now; false says why.
    [[nodiscard]] bool CanLaunch(std::string& error);
    [[nodiscard]] bool Launch(const PlayTarget& target, PlayTopology topology, std::string& error);
    void Stop();
    [[nodiscard]] bool IsPlaying();

    // Registers stop/project and the host port. Play commands are PlayLoop's.
    void RegisterCommands(ConsoleRegistry& registry, std::string_view commandOwner);

private:
    // Resolves the prebuilt `app` host: beside the editor (installed SDK layout),
    // else build/app/app (the build tree, where editor and app sit in sibling dirs).
    [[nodiscard]] std::string ResolveHostAppPath() const;
    // Where the game is to record itself; none when it is not to, or there is nowhere for it.
    [[nodiscard]] std::optional<std::filesystem::path> NextRecording(const FileSeries& recordings);
    // Runs the project's game in `session`.
    [[nodiscard]] bool Start(PieSession& session, const std::string& app, const std::vector<std::string>& startupArgs,
                             std::string& error);
    [[nodiscard]] bool LaunchHosted(const std::string& app, const std::vector<std::string>& startupArgs,
                                    std::string& error);

    Engine&            Engine_;
    ProjectDescriptor* Project_ = nullptr;
    PieSession         Pie;
    // The authority process of a hosted session. Separate from Pie because the
    // two have different lifetimes to manage and different arguments; a session
    // stops client first so the host sees it leave.
    PieSession         HostPie;
    unsigned           Launches = 0;
};
