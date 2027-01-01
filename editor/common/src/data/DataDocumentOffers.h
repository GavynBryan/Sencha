#pragma once

#include "icons/IconId.h"
#include "project/ProjectFiles.h"
#include "workspaces/ExplorerTable.h"
#include "workspaces/facets/ResourceFacet.h"

#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

class ActionCatalog;
class ActionContext;
class DataDocument;
class DataDocumentSheet;
class DocumentSourceSet;

// What every workspace of data documents offers over the one in hand, and over those of the project.

// `first` ends whatever would be lost or left open by it.
void OfferSave(ActionCatalog& catalog, ActionContext& context, DataDocumentSheet& sheet, DocumentSourceSet& sources,
               std::function<void()> first = {});
void OfferClose(ActionCatalog& catalog, ActionContext& context, DataDocumentSheet& sheet, std::string id,
                std::function<void()> first = {});

struct DataFileListing
{
    std::string Id;
    std::string Title;
    IconId Icon = IconId::Folder;
    std::function<std::span<const ProjectFile>()> Files = {};
    std::function<const DataDocument*()> InHand = {};
    std::vector<std::string> Actions = {};
    // Said when no file's name holds what is typed.
    std::string Empty = {};
    std::function<void(std::string_view assetPath)> Choose = {};
};
// Those files by name, the one in hand marked, under the key every workspace lists its files by.
[[nodiscard]] ExplorerRow DataFileExplorer(DataFileListing listing);

// The document in hand as what the workspace is about; null for none.
[[nodiscard]] WorkspaceResourceFacet DataFileInHand(std::string role, std::string_view explorer, const DataDocument* document);
