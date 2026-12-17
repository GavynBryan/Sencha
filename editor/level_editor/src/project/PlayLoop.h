#pragma once

#include "CookSession.h"
#include "LoadableScenes.h"
#include "PlayTarget.h"
#include "problems/ProblemList.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class ConsoleRegistry;
class LoggingProvider;
class WorldDocument;
struct ProjectDescriptor;

// What Play asks of the editor around it. Each returns false, saying why, to
// stop the play.
struct PlayHost
{
    // Writes every open document.
    std::function<bool(std::string& error)> Save;
    std::function<bool(std::string& error)> CanLaunch;
    std::function<bool(const PlayTarget& target, PlayTopology topology, std::string& error)> Launch;
};

// Decides what Play saves, cooks and launches, and in what order: a save, a cook
// of everything the level can load, then a session. The work of each belongs to
// the documents, CookSession and PieDriver. The rules are in
// docs/editor/level-design.md, "Play".
class PlayLoop
{
public:
    PlayLoop(LoggingProvider& logging, CookSession& cook, const WorldDocument& world,
             const ProjectDescriptor* project, PlayHost host);

    // Plays `map` when it is given, and otherwise the level or world open, or
    // with a prefab open the one last open or played. Returns once the cook has
    // started; false, with a problem, when it could not.
    bool Play(PlayTopology topology, std::string_view profileId, std::string_view map = {});

    // Once a frame: remembers what is open, and lets go of a problem that the
    // author has moved on from.
    void Update();

    // Whether a play is waiting on its cook.
    [[nodiscard]] bool IsPreparing() const { return Preparing; }
    // Why the last play did not launch: none once it did.
    [[nodiscard]] const std::optional<Problem>& Stopped() const { return StoppedBy; }

    // Registers play and playserver. `profileId` names the profile to cook with.
    void RegisterCommands(ConsoleRegistry& registry, std::string_view commandOwner,
                          std::function<std::string()> profileId);

private:
    bool Stop(ProblemSeverity severity, std::string why);
    void Cooked(CookOutcome outcome, const PlayTarget& target, PlayTopology topology);
    [[nodiscard]] std::optional<PlayTarget> Choose(std::string_view map, std::string& why);
    [[nodiscard]] bool IsPlayable(const PlayTarget& target) const;
    void NoteOpen();

    LoggingProvider& Logging;
    CookSession& Cook;
    const WorldDocument& World_;
    const ProjectDescriptor* Project_ = nullptr;
    PlayHost Host;

    PlayTargetHistory History;
    LoadableScenes Scenes;
    std::optional<PlayTarget> Open; // as last noted
    bool Preparing = false;
    std::optional<Problem> StoppedBy;
    // Expires with the loop, so a cook that finishes later reaches nothing.
    std::shared_ptr<bool> Alive = std::make_shared<bool>(true);
};
