#include "authoring/PrefabCreation.h"

#include "project/ProjectFileSteps.h"
#include "properties/SettingProperties.h"
#include "text/PathLeaf.h"

#include <core/assets/AssetPath.h>

#include <algorithm>
#include <array>
#include <format>
#include <utility>

namespace
{
constexpr std::string_view kSceneExtension = ".sscene";
constexpr std::string_view kDataExtension = ".sdata";
constexpr std::string_view kDefinitionKey = "own:";
constexpr std::array<std::string_view, 2> kDerivations{ "Variant", "Copy" };

std::string_view FolderPart(std::string_view assetPath)
{
    return assetPath.substr(0, assetPath.size() - PathLeaf(assetPath).size());
}

std::string_view WithoutExtension(std::string_view path, std::string_view extension)
{
    return path.ends_with(extension) ? path.substr(0, path.size() - extension.size()) : path;
}

// "combat/guard" of "asset://data/combat/guard.sdata": files in different folders often share a name.
std::string_view NameWithFolder(std::string_view assetPath)
{
    const std::string_view path = ContentRelativePath(assetPath);
    const std::size_t name = path.size() - PathLeaf(path).size();
    const std::size_t above = name > 1 ? path.rfind('/', name - 2) : std::string_view::npos;
    return WithoutExtension(above == std::string_view::npos ? path : path.substr(above + 1), kDataExtension);
}

// The files an order makes, as places in the project.
std::string FilesOf(const PrefabOrder& order)
{
    if (order.Scene.To.empty())
        return "None until it has a name";
    std::string files(ContentRelativePath(order.Scene.To));
    for (const DerivedAsset& definition : order.Along)
        files += std::format(", {}", ContentRelativePath(definition.To));
    return files;
}

PropertyNode DefinitionRow(const NamedDefinition& definition)
{
    std::string key = std::string(kDefinitionKey) + definition.AssetPath;
    std::string name(NameWithFolder(definition.AssetPath));
    if (definition.OnlyBuiltOn)
        return NoteProperty(std::move(key), std::move(name), "Always, as it is only there to be built on");
    return ToggleProperty(std::move(key), std::move(name), definition.ComesAlong,
                          "Off, both prefabs use the same file and a change to it changes both");
}
} // namespace

void PrefabCreation::Begin(std::string original, AssetId originalId, std::vector<NamedDefinition> definitions,
                           std::uint64_t over)
{
    Original = std::move(original);
    Over = over;
    OriginalId = originalId;
    Definitions = std::move(definitions);
    std::ranges::stable_partition(Definitions, &NamedDefinition::ComesAlong);
    How = PrefabDerivation::Variant;
    Path = std::string(WithoutExtension(ContentRelativePath(Original), kSceneExtension)) + "_new";
    Problem.clear();
}

PrefabOrder PrefabCreation::Order() const
{
    const std::string scene = RenamedPath(Original, WithoutExtension(Path, kSceneExtension));
    PrefabOrder order{ .How = How, .Scene = { Original, OriginalId, scene }, .Along = {} };
    if (scene.empty())
        return order;
    const std::string_view name = WithoutExtension(PathLeaf(scene), kSceneExtension);
    for (const NamedDefinition& definition : Definitions)
    {
        if (!definition.ComesAlong)
            continue;
        const std::string_view folder = FolderPart(definition.AssetPath);
        std::string to = std::format("{}{}{}", folder, name, kDataExtension);
        // Two of one folder cannot both take the prefab's name.
        if (std::ranges::find(order.Along, to, &DerivedAsset::To) != order.Along.end())
            to = std::format("{}{}_{}", folder, name, PathLeaf(definition.AssetPath));
        order.Along.push_back({ definition.AssetPath, definition.Id, std::move(to) });
    }
    return order;
}

std::vector<PropertyNode> PrefabCreation::Nodes() const
{
    PropertyNode prefab = GroupProperty("prefab", std::format("From {}", PathLeaf(Original)));
    prefab.Children.push_back(TextProperty("path", "Name", Path, "Where it goes in the project: a slash puts it in another folder"));
    prefab.Children.push_back(ChoiceProperty(
        "how", "Make a", kDerivations, static_cast<std::size_t>(How),
        "A variant follows later changes to the original, except where you change it. A copy does not."));
    std::vector<PropertyNode> nodes{ std::move(prefab) };
    if (!Definitions.empty())
    {
        PropertyNode own = GroupProperty("own", "Give it its own");
        for (const NamedDefinition& definition : Definitions)
            own.Children.push_back(DefinitionRow(definition));
        nodes.push_back(std::move(own));
    }
    PropertyNode finish = GroupProperty("finish", "Make it");
    if (!Problem.empty())
        finish.Children.push_back(NoteProperty("problem", "Not made", Problem));
    finish.Children.push_back(NoteProperty("create", "Files", FilesOf(Order())));
    finish.Children.back().Descriptor.Verbs.push_back({ .Id = "create", .Label = "Create" });
    finish.Children.push_back(NoteProperty("cancel", "Or not", "Nothing is made"));
    finish.Children.back().Descriptor.Verbs.push_back({ .Id = "cancel", .Label = "Cancel" });
    nodes.push_back(std::move(finish));
    return nodes;
}

PropertyEditResult PrefabCreation::CommitEdit(std::string_view key, std::string_view value)
{
    if (key == "path")
    {
        Path = std::string(value);
        return PropertyEditResult::Applied;
    }
    if (key == "how")
    {
        const std::optional<std::size_t> chosen = ParseChoice(value, kDerivations);
        if (!chosen)
            return PropertyEditResult::Refused;
        How = static_cast<PrefabDerivation>(*chosen);
        return PropertyEditResult::Applied;
    }
    if (!key.starts_with(kDefinitionKey))
        return PropertyEditResult::Gone;
    const auto definition =
        std::ranges::find(Definitions, key.substr(kDefinitionKey.size()), &NamedDefinition::AssetPath);
    if (definition == Definitions.end())
        return PropertyEditResult::Gone;
    if (definition->OnlyBuiltOn)
        return PropertyEditResult::Refused;
    definition->ComesAlong = value == "true";
    return PropertyEditResult::Applied;
}

PropertyEditResult PrefabCreation::Act(std::string_view key, std::string_view verb, std::string_view)
{
    if (key == "cancel" && verb == "cancel")
    {
        Cancel();
        return PropertyEditResult::Applied;
    }
    if (key != "create" || verb != "create")
        return PropertyEditResult::Gone;
    Problem.clear();
    const PrefabOrder order = Order();
    if (order.Scene.To.empty())
        Problem = "Give it a name.";
    else if (std::string error; !Create(order, error))
        Problem = error.empty() ? std::string("The prefab could not be made.") : std::move(error);
    if (!Problem.empty())
        return PropertyEditResult::Refused;
    Cancel();
    return PropertyEditResult::Applied;
}
