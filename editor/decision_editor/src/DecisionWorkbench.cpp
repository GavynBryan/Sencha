#include "DecisionWorkbench.h"

#include "data/DataDocument.h"
#include "decision/DecisionProfileData.h"
#include "json/JsonObjectEdit.h"
#include "map/DecisionStateMap.h"
#include "vocabulary/ProjectVocabulary.h"

#include <assets/runtime/RuntimeAssets.h>

#include <algorithm>
#include <iterator>
#include <utility>
#include <variant>

namespace
{
std::vector<ProjectFile> FilesOfTypes(const std::vector<std::filesystem::path>& roots,
                                      const std::vector<std::string>& types)
{
    std::vector<ProjectFile> files;
    for (const std::string& type : types)
        std::ranges::move(ScanProjectFilesOfSubtype(roots, type), std::back_inserter(files));
    return files;
}
} // namespace

DecisionWorkbench::DecisionWorkbench(const RuntimeAssets& assets, DataDocumentStore& store,
                                     ProjectVocabulary& vocabulary, std::vector<std::filesystem::path> roots)
    : Documents(store, DataDocumentsUnder(roots, DecisionProfileTypes(assets.DataSchemas)))
    , Vocabulary(vocabulary)
    , Types(DecisionProfileTypes(assets.DataSchemas))
    , Roots(std::move(roots))
    , Files(FilesOfTypes(Roots, Types))
{
}

void DecisionWorkbench::Refresh()
{
    Files = FilesOfTypes(Roots, Types);
    Vocabulary.Forget();
}

const JsonValue* DecisionWorkbench::Data() const
{
    const DataDocument* profile = Documents.Active();
    return profile != nullptr ? profile->WholeData() : nullptr;
}

void DecisionWorkbench::Read()
{
    const DataDocument* profile = Documents.Active();
    const JsonValue* data = Data();
    const std::string path = data != nullptr ? profile->VirtualPath() : std::string();
    // Asked first: it is what declares the names again, under a new revision.
    (void)Vocabulary.Names();
    // Of every document, since a profile changes with those it inherits from.
    const std::uint64_t revision = Documents.Store().Revision();
    if (Last && Last->Path == path && Last->Revision == revision && Last->Names == Vocabulary.Revision())
        return;
    const std::optional<Reading> before = std::exchange(
        Last, Reading{ .Path = path, .Data = data != nullptr ? *data : JsonValue(), .Revision = revision,
                       .Names = Vocabulary.Revision() });
    IsMapStale = true;
    // It may be about another part by now.
    FocusPath.clear();
    if (before && before->Path == path)
    {
        Follow(*before);
        return;
    }
    ++PlaceShown;
    SelectedPaths.clear();
}

void DecisionWorkbench::Follow(const Reading& before)
{
    std::vector<std::string> kept;
    for (const std::string& path : SelectedPaths)
        if (const std::optional<DecisionPartAt> was = FindDecisionPartAt(before.Data, path))
            if (const std::optional<DecisionPart> is = FollowDecisionPart(before.Data, Last->Data, was->Part))
                kept.push_back(DecisionPartPath(*is));
    SelectedPaths = std::move(kept);
}

std::uint64_t DecisionWorkbench::Place()
{
    Read();
    return PlaceShown;
}

const std::vector<std::string>& DecisionWorkbench::Selected()
{
    Read();
    return SelectedPaths;
}

void DecisionWorkbench::Select(std::vector<std::string> paths)
{
    Read();
    std::erase_if(paths, [&](const std::string& path) {
        const std::optional<DecisionPartAt> at = FindDecisionPartAt(Last->Data, path);
        return !at || !at->Rest.empty();
    });
    SelectedPaths = std::move(paths);
    FocusPath.clear();
    IsMapStale = true;
}

std::optional<DecisionPart> DecisionWorkbench::SelectedPart()
{
    if (Selected().size() != 1)
        return std::nullopt;
    return FindDecisionPartAt(Last->Data, SelectedPaths.front())->Part;
}

std::string DecisionWorkbench::SelectedState()
{
    const std::optional<DecisionPart> part = SelectedPart();
    return part && part->State && !part->Exit ? ReadMemberString(*FindDecisionPart(Last->Data, *part), "name")
                                              : std::string();
}

std::string DecisionWorkbench::RowOf(const DecisionPart& part)
{
    return Profile()->Composes() ? DecisionPartPathByName(Last->Data, part) : DecisionPartPath(part);
}

std::string DecisionWorkbench::ShownPath()
{
    const std::optional<DecisionPart> part = SelectedPart();
    return part ? RowOf(*part) : std::string();
}

std::string DecisionWorkbench::Focus()
{
    Read();
    return FocusPath;
}

void DecisionWorkbench::Reveal(std::string_view path)
{
    Read();
    const std::optional<DecisionPartAt> at = FindDecisionPartAt(Last->Data, path);
    Select(at ? std::vector{ DecisionPartPath(at->Part) } : std::vector<std::string>{});
    if (!at)
        FocusPath = std::string(path);
    else if (!at->Rest.empty())
        FocusPath = RowOf(at->Part) + std::string(at->Rest);
}

const DecisionWorkbench::Shown& DecisionWorkbench::Map()
{
    Read();
    if (!std::exchange(IsMapStale, false))
        return MapShown;
    ++MapShown.Revision;
    MapShown.Map = {};
    if (const DataDocument* profile = Profile(); profile != nullptr)
    {
        const AuthoringNames names = Vocabulary.Names().Declared();
        MapShown.Map = MapDecisionStates({ .Data = Last->Data, .Names = names,
                                           .Problems = profile->ValidationErrors(), .Selected = SelectedPaths });
    }
    return MapShown;
}

std::string DecisionWorkbench::Take(const MapAsk& ask)
{
    if (const auto* select = std::get_if<MapSelect>(&ask))
        Select(SelectedAfter(*select, Selected()));
    const auto* open = std::get_if<MapOpen>(&ask);
    if (open == nullptr || !open->IsArrow)
        return {};
    Read();
    const std::optional<DecisionPartAt> exit = FindDecisionPartAt(Last->Data, open->Key);
    const std::optional<std::size_t> state =
        exit ? DecisionStateLedTo(Last->Data, *FindDecisionPart(Last->Data, exit->Part)) : std::nullopt;
    if (!state)
        return {};
    Select({ DecisionPartPath({ .State = state, .Exit = std::nullopt }) });
    return SelectedPaths.front();
}
