#include "data/DataDocumentOffers.h"

#include "actions/ActionOffer.h"
#include "data/DataDocument.h"
#include "data/DataDocumentSheet.h"
#include "documents/DocumentSourceSet.h"
#include "text/PathLeaf.h"
#include "workspaces/TreeOutline.h"

#include <SDL3/SDL_keycode.h>

#include <optional>
#include <utility>

namespace
{
std::vector<OutlineNode> FileNodes(std::span<const ProjectFile> files, const DataDocument* inHand)
{
    const std::string open = inHand != nullptr ? inHand->VirtualPath() : std::string();
    std::vector<OutlineNode> nodes;
    nodes.reserve(files.size());
    for (const ProjectFile& file : files)
        nodes.push_back({ .Key = file.AssetPath, .Label = std::string(PathLeaf(file.AssetPath)),
                          .Current = file.AssetPath == open });
    return nodes;
}
} // namespace

void OfferSave(ActionCatalog& catalog, ActionContext& context, DataDocumentSheet& sheet, DocumentSourceSet& sources,
               std::function<void()> first)
{
    OfferAction(catalog, context, SaveAction(), { .Invoke = [&sheet, &sources, first = std::move(first)] {
                    if (first)
                        first();
                    if (const std::optional<DocumentRef> active = sheet.ActiveRef())
                        (void)sources.Save(*active);
                } });
}

void OfferClose(ActionCatalog& catalog, ActionContext& context, DataDocumentSheet& sheet, std::string id,
                std::function<void()> first)
{
    OfferAction(catalog, context,
                { .Id = std::move(id), .Label = "Close", .Category = "File",
                  .DefaultChords = { { SDLK_W, { .Ctrl = true } } } },
                { .Invoke = [&sheet, first = std::move(first)] {
                     if (first)
                         first();
                     sheet.CloseActive();
                 },
                  .Enabled = [&sheet] { return sheet.Documents().Active() != nullptr; } });
}

ExplorerRow DataFileExplorer(DataFileListing listing)
{
    ExplorerRow row{ .Id = std::move(listing.Id), .Title = std::move(listing.Title), .Icon = listing.Icon,
                     .Chords = { { SDLK_A, {} } } };
    row.Choose = [choose = std::move(listing.Choose)](std::string_view key, ExplorerChoice, std::size_t) { choose(key); };
    row.Explore = [listing = std::move(listing), outline = TreeOutline{}](const ExplorerQuery& query) mutable {
        ExplorerPage page = outline.Explore(FileNodes(listing.Files(), listing.InHand()), query);
        page.Actions = listing.Actions;
        page.Empty = listing.Empty;
        return page;
    };
    return row;
}

WorkspaceResourceFacet DataFileInHand(std::string role, std::string_view explorer, const DataDocument* document)
{
    return { .Role = std::move(role), .Primary = true, .Explorer = std::string(explorer),
             .Active = { .Label = document != nullptr ? std::string(PathLeaf(document->VirtualPath())) : std::string{} } };
}
