#include "project/ReferenceIndex.h"

#include "scene_source/Json5Convert.h"
#include "scene_source/Json5Parser.h"

#include <core/assets/AssetRefCodec.h>

#include <algorithm>
#include <array>
#include <unordered_map>
#include <unordered_set>

namespace
{
constexpr std::array<std::string_view, 6> kDocuments = { ".smat", ".sscene", ".sdata",
                                                         ".sworld", ".sanimscenario", ".json" };

// A scene source cooks under its own stem (`DeriveDocumentCookPaths`), so a
// reference to the cooked form names the source.
constexpr std::string_view kCookedScene = ".smap";
constexpr std::string_view kSceneSource = ".sscene";

} // namespace

bool NamesOtherFiles(std::string_view extension)
{
    return std::ranges::find(kDocuments, extension) != kDocuments.end();
}

std::string CookedSceneOf(std::string_view scenePath)
{
    if (!scenePath.ends_with(kSceneSource))
        return std::string(scenePath);
    return std::string(scenePath.substr(0, scenePath.size() - kSceneSource.size())) + std::string(kCookedScene);
}

std::string ReferencedFile(std::string_view reference)
{
    reference = reference.substr(0, reference.find('#'));
    if (reference.ends_with(kCookedScene))
        return std::string(reference.substr(0, reference.size() - kCookedScene.size())) + std::string(kSceneSource);
    return std::string(reference);
}

std::vector<AssetRef> ReferencesIn(std::string_view text)
{
    const std::optional<Json5Value> document = Json5Parse(text);
    return document.has_value() ? CollectAssetRefs(Json5ToJson(*document)) : std::vector<AssetRef>{};
}

namespace
{
// The files a reference can name, by id and by path.
class NamedFiles
{
public:
    void Add(AssetId id, std::string path)
    {
        ById.emplace(id, path);
        Paths.insert(std::move(path));
    }

    // Empty when it names none of them.
    [[nodiscard]] std::string Find(const AssetRef& reference) const
    {
        if (const auto known = reference.Id.IsValid() ? ById.find(reference.Id) : ById.end(); known != ById.end())
            return known->second;
        std::string byPath = ReferencedFile(reference.Path);
        return Paths.contains(byPath) ? byPath : std::string{};
    }

private:
    std::unordered_map<AssetId, std::string> ById;
    std::unordered_set<std::string> Paths;
};
}

void ReferenceIndex::Refresh(std::span<const ProjectFile> files, std::span<const ContentRootAsset> elsewhere,
                             const ReadText& read)
{
    std::unordered_set<std::string_view> present;
    for (const ProjectFile& file : files)
    {
        present.insert(file.AssetPath);
        if (!NamesOtherFiles(file.Extension))
            continue;
        const auto known = Documents.find(file.AssetPath);
        if (known != Documents.end() && known->second.Size == file.Size && known->second.Modified == file.Modified)
            continue;
        const std::optional<std::string> text = read(file.FilePath);
        Documents[file.AssetPath] = { .Size = file.Size,
                                      .Modified = file.Modified,
                                      .References = text.has_value() ? ReferencesIn(*text) : std::vector<AssetRef>{} };
    }
    std::erase_if(Documents, [&](const auto& entry) { return !present.contains(entry.first); });

    NamedFiles named;
    for (const ProjectFile& file : files)
        named.Add(AssetIdOf(file), file.AssetPath);
    for (const ContentRootAsset& asset : elsewhere)
        named.Add(asset.Entry.Id.IsValid() ? asset.Entry.Id : AssetIdOfPath(asset.Entry.Path),
                  ReferencedFile(asset.Entry.Path));

    UsesOf.clear();
    UsersOf.clear();
    MissingOf.clear();
    for (const auto& [user, document] : Documents)
        for (const AssetRef& reference : document.References)
        {
            std::string used = named.Find(reference);
            if (used.empty())
                MissingOf[user].push_back(reference.Path.empty() ? AssetIdToString(reference.Id) : reference.Path);
            else if (used != user)
            {
                UsersOf[used].push_back(user);
                UsesOf[user].push_back(std::move(used));
            }
        }
    for (auto* table : { &UsesOf, &UsersOf, &MissingOf })
        for (auto& [name, list] : *table)
        {
            std::ranges::sort(list);
            const auto repeated = std::ranges::unique(list);
            list.erase(repeated.begin(), repeated.end());
        }
}

std::span<const std::string> ReferenceIndex::Find(const ByName<std::vector<std::string>>& table,
                                                  std::string_view assetPath)
{
    const auto found = table.find(assetPath);
    return found != table.end() ? std::span<const std::string>(found->second) : std::span<const std::string>{};
}

std::span<const std::string> ReferenceIndex::Uses(std::string_view assetPath) const
{
    return Find(UsesOf, assetPath);
}

std::span<const std::string> ReferenceIndex::UsedBy(std::string_view assetPath) const
{
    return Find(UsersOf, assetPath);
}

std::span<const std::string> ReferenceIndex::Missing(std::string_view assetPath) const
{
    return Find(MissingOf, assetPath);
}
