#include <app/ContentCommands.h>

#include <app/Engine.h>
#include <app/RuntimeContent.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetPath.h>
#include <core/assets/AssetRegistry.h>
#include <core/console/ConsoleRegistry.h>
#include <core/console/ConsoleService.h>

#include <format>
#include <span>
#include <string>
#include <vector>

namespace
{
std::string MountText(const AssetRegistry& registry, ContentMountId mount)
{
    if (mount == kNoMount)
        return "no mount";
    return std::format("mount {} at {}", mount.Value, registry.Mounts()[mount.Value].generic_string());
}

ConsoleResult ListMounts(const AssetRegistry& registry)
{
    std::vector<std::size_t> read(registry.Mounts().size());
    for (const auto& [path, record] : registry.Records())
        ++read[record.Mount.Value];

    ConsoleResult result;
    result.Info("later mounts replace earlier ones");
    for (std::uint32_t i = 0; i < read.size(); ++i)
        result.Info(std::format("{}: {} assets read", MountText(registry, ContentMountId{ i }), read[i]));
    return result;
}

ConsoleResult ExplainAsset(const AssetRegistry& registry, std::string_view named)
{
    const std::string path = IsValidAssetPath(named) ? std::string(named) : AssetPathOf(named);
    const std::vector<const AssetRecord*> holders = registry.HoldersOf(path);
    ConsoleResult result;
    if (holders.empty())
    {
        result.Status = ConsoleStatus::ExecutionFailed;
        result.Error(std::format("no mount holds '{}'", path));
        return result;
    }
    result.Info(std::format("{} is read from {}", path, MountText(registry, holders.front()->Mount)));
    for (const AssetRecord* replaced : std::span(holders).subspan(1))
        result.Info(std::format("  replacing {}", MountText(registry, replaced->Mount)));
    return result;
}
} // namespace

void RegisterContentCommands(ConsoleService& console, Engine& engine)
{
    console.Registry().RegisterCommand({
        .Name = "content.mounts",
        .Owner = "engine",
        .Usage = "content.mounts",
        .Help = "List the content mounts in order, and how many assets are read from each.",
        .Examples = { "content.mounts" },
        .Flags = ConsoleCommandFlags::Developer,
        .RequiredPhase = ConsolePhase::GameLoaded,
        .Callback = [&engine](ConsoleExecutionContext&, std::span<const std::string>) {
            return ListMounts(engine.Content().Assets().Registry);
        },
    });
    console.Registry().RegisterCommand({
        .Name = "content.which",
        .Owner = "engine",
        .Usage = "content.which <asset path>",
        .Help = "Say which mount an asset is read from, and which mounts' it replaces.",
        .Examples = { "content.which animation/engine.facts.sdata" },
        .Flags = ConsoleCommandFlags::Developer,
        .RequiredPhase = ConsolePhase::GameLoaded,
        .Callback = [&engine](ConsoleExecutionContext&, std::span<const std::string> args) {
            if (args.size() == 1)
                return ExplainAsset(engine.Content().Assets().Registry, args[0]);
            ConsoleResult result;
            result.Status = ConsoleStatus::InvalidArguments;
            result.Error("content.which takes one asset path");
            return result;
        },
    });
}
