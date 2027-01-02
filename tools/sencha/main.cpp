#include "project/Project.h"

#include <assets/cook/ContentImporters.h>
#include <assets/cook/ImportOnDemand.h>
#include <assets/package/PackageFileOutput.h>
#include <assets/package/PackageFormat.h>
#include <assets/package/PackageGroups.h>
#include <assets/package/PackageLayout.h>
#include <assets/runtime/ContentMount.h>
#include <assets/runtime/ContentRoot.h>
#include <assets/runtime/EngineContentRoot.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/logging/ConsoleLogSink.h>
#include <core/logging/LoggingProvider.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/serialization/SceneSerializer.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <format>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace
{
constexpr int kFailed = 1;
constexpr int kBadArguments = 2;

constexpr std::string_view kUsage =
    "usage: sencha cook <folder>\n"
    "       sencha package <folder> <file.spak> [--project <file.senchaproj> --group <name>] [--build <id>]\n"
    "cook imports what changed in a content root's sources, and lists all it holds for a mount to read. Levels are\n"
    "cooked by kyusu_batch.\n"
    "package writes a cooked content root as one package. With a project it writes one of the project's groups:\n"
    "'shared', or one its file declares. --build says which build of the game the\n"
    "package is for, and the log states it when the package is mounted.\n";

int FailWith(int code, std::string_view why)
{
    std::fprintf(stderr, "sencha: %.*s\n", static_cast<int>(why.size()), why.data());
    return code;
}

int Cook(const std::string& root, LoggingProvider& logging)
{
    std::error_code ec;
    if (!std::filesystem::is_directory(root, ec))
        return FailWith(kFailed, std::format("there is no folder '{}'", root));
    const ContentImporterSet importers;
    return ImportAssetsOnDemand(root, importers.Registry(), logging) ? 0 : kFailed;
}

struct PackageOrder
{
    std::filesystem::path Root;
    std::filesystem::path File;
    std::string Project;
    std::string Group;
    std::string Build;
};

std::optional<PackageOrder> ReadPackageOrder(std::span<const std::string> arguments)
{
    PackageOrder order;
    std::vector<std::string> named;
    const std::pair<std::string_view, std::string*> options[] = {
        { "--project", &order.Project }, { "--group", &order.Group }, { "--build", &order.Build }
    };
    for (std::size_t at = 0; at < arguments.size(); ++at)
    {
        const auto option = std::ranges::find(options, arguments[at], &std::pair<std::string_view, std::string*>::first);
        if (option == std::end(options))
            named.push_back(arguments[at]);
        else if (++at < arguments.size())
            *option->second = arguments[at];
        else
            return std::nullopt;
    }
    if (named.size() != 2 || order.Project.empty() != order.Group.empty())
        return std::nullopt;
    order.Root = named[0];
    order.File = named[1];
    return order;
}

// The roots a game of the project mounts, up to `root`: what its assets were authored over.
std::optional<std::vector<std::filesystem::path>> RootsUpTo(const std::filesystem::path& root,
                                                            const ProjectDescriptor& project)
{
    std::vector<std::filesystem::path> roots = RootsAGameMounts(project.ContentRoots);
    const auto last = std::ranges::find_if(roots, [&](const std::filesystem::path& mounted) {
        std::error_code ec;
        return std::filesystem::equivalent(mounted, root, ec);
    });
    if (last == roots.end())
        return std::nullopt;
    roots.erase(std::next(last), roots.end());
    return roots;
}

int Package(const PackageOrder& order, LoggingProvider& logging)
{
    if (!IsPackageFile(order.File))
        return FailWith(kBadArguments, std::format("a package's name ends in {}, which '{}' does not", kPackageExtension,
                                                   order.File.string()));
    std::string error;
    ProjectDescriptor project;
    std::vector<std::filesystem::path> roots{ order.Root };
    if (!order.Project.empty())
    {
        if (!ProjectDescriptor::Load(order.Project, project, &error))
            return FailWith(kFailed, error);
        if (!HasPackageGroup(project.PackageGroups, order.Group))
            return FailWith(kFailed, std::format("the project has no package group '{}'", order.Group));
        std::optional<std::vector<std::filesystem::path>> mounted = RootsUpTo(order.Root, project);
        if (!mounted)
            return FailWith(kFailed, std::format("'{}' is not a content root of the project", order.Root.string()));
        roots = std::move(*mounted);
    }

    ComponentSerializerRegistry serializers;
    RegisterEngineSceneSerializers(serializers);
    RuntimeAssets assets(logging, serializers);
    for (const std::filesystem::path& root : roots)
        if (!MountContentRoot(root, assets).Error.empty())
            return kFailed; // which the mount logged

    ContentRootAssets held = ReadContentRoot(order.Root, error);
    if (!error.empty())
        return FailWith(kFailed, std::format("'{}': {}", order.Root.string(), error));
    std::vector<PackagedRun> runs = LayOutPackage(std::move(held.Held), assets);
    PackageContents contents = order.Group.empty()
        ? PackageContents{ .Runs = std::move(runs) }
        : ContentsOfGroup(std::move(runs), project.PackageGroups, order.Group);
    contents.Build = order.Build;

    PackageFileOutput output(order.File);
    const std::optional<PackageReport> report = WritePackage(contents, kDefaultPackageVolumeBytes, output, error);
    if (!report)
        return FailWith(kFailed, std::format("'{}' was not written: {}", order.File.string(), error));
    std::printf("%s: %zu assets, %llu bytes of %llu\n", order.File.string().c_str(), report->Assets,
                static_cast<unsigned long long>(report->StoredBytes), static_cast<unsigned long long>(report->RawBytes));
    return 0;
}
}

int main(int argc, char** argv)
{
    const std::vector<std::string> arguments(argv + 1, argv + argc);
    LoggingProvider logging;
    logging.AddSink<ConsoleLogSink>();
    logging.SetMinLevel(LogLevel::Warning);

    const std::string_view command = arguments.empty() ? std::string_view{} : arguments.front();
    if (command == "cook" && arguments.size() == 2)
        return Cook(arguments[1], logging);
    if (command == "package")
        if (const std::optional<PackageOrder> order = ReadPackageOrder(std::span(arguments).subspan(1)))
            return Package(*order, logging);
    return FailWith(kBadArguments, kUsage);
}
