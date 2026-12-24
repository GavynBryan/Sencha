#include <app/LevelCommands.h>

#include <app/Engine.h>
#include <app/LevelChange.h>
#include <app/LoadedLevel.h>
#include <core/console/ConsoleRegistry.h>
#include <core/console/ConsoleService.h>
#include <math/geometry/3d/Transform3d.h>
#include <runtime/spawn/SceneSpawnService.h>
#include <zone/ZoneId.h>

#include <exception>
#include <optional>
#include <span>
#include <string>

namespace
{
[[nodiscard]] LevelChangeRequest FreshTravelTo(LevelReference level)
{
    return LevelChangeRequest::Travel(std::move(level), LevelMemory::Authored);
}

[[nodiscard]] ConsoleResult ChangeLevel(Engine& engine, LevelChangeRequest request)
{
    ConsoleResult result;
    const std::string name = request.Level().Name;
    const LevelChangeAdmission admission = engine.LevelChanges().Request(std::move(request));
    if (admission == LevelChangeAdmission::Accepted)
        result.Info("loading '" + name + "'");
    else
        result.Error("cannot load '" + name + "': " + LevelChangeAdmissionReason(admission));
    return result;
}
[[nodiscard]] std::optional<ZoneId> ParseZoneArgument(const std::string& text, std::string& problem)
{
    std::optional<ZoneId> zone = ZoneIdFromString(text);
    if (!zone.has_value())
        problem = "malformed zone id '" + text + "'";
    return zone;
}
} // namespace

std::optional<LevelChangeRequest> WorldTravelFor(std::span<const std::string> args, std::string& problem)
{
    if (args.empty() || args.size() > 2)
    {
        problem = "usage: world <name> [16-hex start zone id]";
        return std::nullopt;
    }
    LevelChangeRequest request = FreshTravelTo(LevelReference{ .Kind = LevelKind::World, .Name = args[0] });
    if (args.size() == 2)
    {
        const std::optional<ZoneId> zone = ParseZoneArgument(args[1], problem);
        if (!zone.has_value())
            return std::nullopt;
        request.Focused(*zone);
    }
    return request;
}

void RegisterLevelCommands(ConsoleService& console, Engine& engine)
{
    ConsoleRegistry& registry = console.Registry();

    registry.RegisterCommand({
        .Name = "map",
        .Owner = "engine",
        .Usage = "map <path>",
        .Help = "Change level to a cooked scene.",
        .RequiredPhase = ConsolePhase::GameLoaded,
        .Callback = [&engine](ConsoleExecutionContext&,
                                        std::span<const std::string> args) {
            if (args.size() != 1)
                return ConsoleResult::WrongArguments("usage: map <path>");
            return ChangeLevel(engine, FreshTravelTo(LevelReference{ .Kind = LevelKind::Scene, .Name = args[0] }));
        },
    });

    registry.RegisterCommand({
        .Name = "world",
        .Owner = "engine",
        .Usage = "world <name> [16-hex start zone id]",
        .Help = "Change level to a cooked partitioned world, streaming its zones around the start zone.",
        .RequiredPhase = ConsolePhase::GameLoaded,
        .Callback = [&engine](ConsoleExecutionContext&,
                                        std::span<const std::string> args) {
            std::string problem;
            std::optional<LevelChangeRequest> request = WorldTravelFor(args, problem);
            return request.has_value() ? ChangeLevel(engine, std::move(*request))
                                       : ConsoleResult::WrongArguments(std::move(problem));
        },
    });

    registry.RegisterCommand({
        .Name = "zone",
        .Owner = "engine",
        .Usage = "zone <16-hex zone id>",
        .Help = "Focus the loaded world on a zone.",
        .RequiredPhase = ConsolePhase::GameLoaded,
        .Callback = [&engine](ConsoleExecutionContext&,
                              std::span<const std::string> args) {
            if (args.size() != 1)
                return ConsoleResult::WrongArguments("usage: zone <16-hex zone id>");
            std::string problem;
            const std::optional<ZoneId> zone = ParseZoneArgument(args[0], problem);
            return zone.has_value() ? engine.Level().FocusZone(*zone) : ConsoleResult::WrongArguments(std::move(problem));
        },
    });

    registry.RegisterCommand({
        .Name = "zones",
        .Owner = "engine",
        .Usage = "zones",
        .Help = "Print world partition demand and residency.",
        .RequiredPhase = ConsolePhase::GameLoaded,
        .Callback = [&engine](ConsoleExecutionContext&,
                              std::span<const std::string>) {
            return engine.Level().DescribeZones();
        },
    });

    registry.RegisterCommand({
        .Name = "scene.spawn",
        .Owner = "engine",
        .Usage = "scene.spawn <asset://...smap> [x y z]",
        .Help = "Spawn a cooked scene at the given position (origin by default).",
        .Flags = ConsoleCommandFlags::Cheat | ConsoleCommandFlags::AuthorityOnly,
        .RequiredPhase = ConsolePhase::GameLoaded,
        .Callback = [&engine](ConsoleExecutionContext&,
                              std::span<const std::string> args) {
            ConsoleResult result;
            if (args.size() != 1 && args.size() != 4)
                return ConsoleResult::WrongArguments("usage: scene.spawn <asset://...smap> [x y z]");
            Transform3f root = Transform3f::Identity();
            if (args.size() == 4)
            {
                try
                {
                    root.Position = Vec3d(std::stof(args[1]), std::stof(args[2]),
                                          std::stof(args[3]));
                }
                catch (const std::exception&)
                {
                    return ConsoleResult::WrongArguments("scene.spawn: position must be three numbers");
                }
            }
            const SceneSpawnId id = engine.Spawns().RequestSpawn(args[0], root);
            result.Info("spawn " + std::to_string(id.Value) + " requested ("
                        + SceneSpawnStatusName(engine.Spawns().Status(id)) + ")");
            return result;
        },
    });

    registry.RegisterCommand({
        .Name = "scene.despawn",
        .Owner = "engine",
        .Usage = "scene.despawn <spawn id>",
        .Help = "Destroy a live scene spawn's entities.",
        .Flags = ConsoleCommandFlags::Cheat | ConsoleCommandFlags::AuthorityOnly,
        .RequiredPhase = ConsolePhase::GameLoaded,
        .Callback = [&engine](ConsoleExecutionContext&,
                              std::span<const std::string> args) {
            ConsoleResult result;
            if (args.size() != 1)
                return ConsoleResult::WrongArguments("usage: scene.despawn <spawn id>");
            SceneSpawnId id{};
            try
            {
                id.Value = std::stoull(args[0]);
            }
            catch (const std::exception&)
            {
                return ConsoleResult::WrongArguments("scene.despawn: id must be a number");
            }
            if (engine.Spawns().RequestDespawn(id))
                result.Info("despawn queued");
            else
                result.Error("spawn " + std::to_string(id.Value) + " is "
                             + SceneSpawnStatusName(engine.Spawns().Status(id)));
            return result;
        },
    });
}
