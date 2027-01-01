#pragma once

#include <world/LevelReference.h>
#include <zone/ZoneId.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

class WorldDocument;
struct ProjectDescriptor;

enum class PlayTopology : std::uint8_t
{
    Alone,
    // A headless authority plus a windowed client joined to it: the topology a
    // shipped session runs, and the only way to see one machine's view of
    // another's simulation.
    Hosted,
};

// What Play can launch: a level by the name `+map` takes, or a world.
struct PlayTarget
{
    LevelReference Level;
    std::filesystem::path WorldFile = {}; // a world's .sworld
    ZoneId Zone = {};                     // where a world starts; its own start zone without one
};

// The level or world `world` has open; none for a document with no file in the
// project's content. Whether a scene is a level is not asked here.
[[nodiscard]] std::optional<PlayTarget> OpenPlayTarget(const WorldDocument& world);
[[nodiscard]] std::vector<std::string> PlayArguments(const PlayTarget& target);
// The game host's flags for the project's game module and content roots.
[[nodiscard]] std::vector<std::string> GameHostArguments(const ProjectDescriptor& project);
// What of the project's that the game host needs is not there; none when all of it is.
[[nodiscard]] std::optional<std::string> MissingToPlay(const ProjectDescriptor& project);
[[nodiscard]] std::string PlayTargetLabel(const PlayTarget& target);

// What this session had open or played, so Play has a level to launch while a
// prefab is being edited.
class PlayTargetHistory
{
public:
    void Note(PlayTarget target);
    // The latest one `playable` accepts.
    [[nodiscard]] std::optional<PlayTarget> Latest(const std::function<bool(const PlayTarget&)>& playable) const;

private:
    std::vector<PlayTarget> Targets; // latest last, each level once
};
