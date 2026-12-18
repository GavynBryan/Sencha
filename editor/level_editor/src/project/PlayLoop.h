#pragma once

#include "CookSession.h"
#include "LoadableScenes.h"
#include "PlayTarget.h"
#include "problems/ProblemList.h"
#include "workspaces/facets/TransportFacet.h"

#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

class ConsoleRegistry;
class LoggingProvider;
class WorldDocument;
struct ProjectDescriptor;

// What Play asks of the editor around it. Each returns false, saying why, to
// stop the play. Play saves through the cook session's save gate.
struct PlayHost
{
    std::function<bool(std::string& error)> CanLaunch;
    std::function<bool(const PlayTarget& target, PlayTopology topology, std::string& error)> Launch;
};

// Decides what Play saves, cooks and launches, in that order; the work of each
// belongs to the documents, CookSession and PieDriver. The rules are in
// docs/editor/level-design.md, "Play".
class PlayLoop
{
public:
    PlayLoop(LoggingProvider& logging, CookSession& cook, const WorldDocument& world,
             const ProjectDescriptor* project, PlayHost host);

    // Plays `map` when it is given, and otherwise the level or world open, or
    // with a prefab open the one last open or played. Returns once the cook has
    // started; false, with a problem, when it could not. While a play waits on
    // its cook, another is refused and that one is left as it was.
    bool Play(PlayTopology topology, std::string_view profileId, std::string_view map = {});

    // Once a frame: remembers what is open, and lets go of a problem that the
    // author has moved on from.
    void Update();

    // Whether a play is waiting on its cook.
    [[nodiscard]] bool IsPreparing() const { return Pending.has_value(); }
    // Why the last play did not launch: none once it did.
    [[nodiscard]] const std::optional<Problem>& Stopped() const { return StoppedBy; }
    // Each scene the last play's cook failed, with the cook's reason: an error
    // where it stopped the play, a warning where the play went on.
    [[nodiscard]] std::span<const Problem> SceneFailures() const { return Failed; }

    // The cook and the play as the transport shows them, given whether a game
    // launched by Play is running. A play stopped by a warning, a cancel, leaves
    // the transport idle and says why.
    [[nodiscard]] WorkspaceTransportFacet TransportFacet(bool playing) const;

    // Registers play and playserver. `profileId` names the profile to cook with.
    void RegisterCommands(ConsoleRegistry& registry, std::string_view commandOwner,
                          std::function<std::string()> profileId);

private:
    struct PendingPlay
    {
        PlayTarget Target;
        PlayTopology Topology = PlayTopology::Alone;
        std::string ProfileId;
        bool Rerun = false; // the cook list is running a second time
    };

    bool Stop(ProblemSeverity severity, std::string why);
    void Forget();
    [[nodiscard]] bool RefreshScenes();
    [[nodiscard]] CookList ListFor(const PlayTarget& target) const;
    [[nodiscard]] bool StartCook();
    void Cooked(CookOutcome outcome);
    [[nodiscard]] bool StopsPlay(const std::string& unit) const;
    [[nodiscard]] bool ReportFailures();
    void Launch();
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
    std::optional<PendingPlay> Pending;
    std::optional<Problem> StoppedBy;
    std::vector<Problem> Failed;
    bool LaunchedPastFailures = false; // the cook's last error is what Failed said, and play went on
};
