#pragma once

#include "properties/PropertyNode.h"

#include "data/DataDocument.h"
#include "data/DataResidentSync.h"
#include "data/MeasuredNames.h"
#include "documents/DocumentSource.h"

#include <assets/data/DataDefinitionStaging.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class DocumentSourceSet;
struct DataSchema;
struct RuntimeAssets;
class TagDeclarations;

// The application's open data documents, one per file however many views show
// it: their edits, saves, journal steps and resident assets. A view holds each
// document it shows; the last to let go closes it, and a document with changes
// is never dropped unless someone chose to.
enum class DataAbstractPaths : std::uint8_t
{
    Exclude,
    Include,
};

class DataDocumentStore final : public DocumentSource
{
public:
    using ChangeObserver = std::function<void(DataDocument& document, bool residentChanged)>;
    using CloseObserver = std::function<void(const DataDocument& document)>;
    using QueryProvider = std::function<const AuthoredQueryRegistry*()>;

    DataDocumentStore(RuntimeAssets& assets, DocumentSourceSet& sources);
    ~DataDocumentStore() override;

    DataDocumentStore(const DataDocumentStore&) = delete;
    DataDocumentStore& operator=(const DataDocumentStore&) = delete;

    // The document for a registered data asset, loaded on first request. One that no view then holds stays open, its
    // steps with it.
    DataDocument* Open(std::string_view virtualPath, std::string& error);
    // Writes `data`, or the subtype's required members, to a new file under
    // `contentRoot`, registers it, and opens it.
    DataDocument* Create(std::string_view subtype, const std::filesystem::path& contentRoot,
                         std::string_view relativePath, std::string& error, const JsonValue* data = nullptr);

    void Hold(const DataDocument& document);
    // Lets go of a held document. The last holder's release closes it: refused,
    // saved first, or dropped with its resident asset put back, as told.
    [[nodiscard]] bool Release(const DataDocument& document, DirtyDisposition disposition, std::string& error);

    [[nodiscard]] DataDocument* Find(std::string_view virtualPath);
    [[nodiscard]] const DataDocument* Find(std::string_view virtualPath) const;
    [[nodiscard]] DocumentRef RefOf(const DataDocument& document) { return { this, document.VirtualPath() }; }

    [[nodiscard]] const DataSchema* SchemaOf(const DataDocument& document) const;
    [[nodiscard]] const DataSchema* SchemaOf(std::string_view subtype) const;
    [[nodiscard]] const DataAssetTypeRegistry& Types() const;
    // Answers with the queries a document's rules may ask, or null when none is known; asked each time they
    // are read, since they may be declared afresh in between.
    void SetQueries(QueryProvider queries) { Queries = std::move(queries); }
    [[nodiscard]] MeasuredNames Measured() const;
    // Which gameplay tags documents may name, and where another is declared; null when none is known.
    void SetTags(TagDeclarations* tags) { DeclaredTags = tags; }
    [[nodiscard]] TagDeclarations* Tags() const { return DeclaredTags; }
    // Every asset there is now, for compiling a document's references.
    [[nodiscard]] std::shared_ptr<const AssetCatalog> CatalogSnapshot() const;
    // A reference as the catalog knows its asset now (AssetRegistry::Current).
    [[nodiscard]] AssetRef Current(AssetRef ref) const;
    [[nodiscard]] bool IsRegistered(std::string_view virtualPath) const;
    // An open document's working subtype or root wins over the file's.
    [[nodiscard]] std::string SubtypeOf(std::string_view virtualPath) const;
    [[nodiscard]] std::optional<JsonValue> CurrentRoot(std::string_view virtualPath) const;
    [[nodiscard]] DataSourceRoot ReadRoot(std::string_view virtualPath) const;
    [[nodiscard]] std::vector<std::string> DataAssetPaths(std::string_view subtype,
                                                          DataAbstractPaths abstract = DataAbstractPaths::Exclude) const;
    // What can be picked where an asset of `type` goes, its data as its documents stand.
    [[nodiscard]] std::vector<std::string> AssetPaths(AssetType type, std::string_view dataSubtype) const;
    // What the asset property at `key` among `rows` may be set to; nothing for another kind of property.
    [[nodiscard]] std::vector<std::string> AssetPathsFor(const std::vector<PropertyNode>& rows, std::string_view key) const;
    [[nodiscard]] bool IsAbstract(std::string_view virtualPath) const;
    [[nodiscard]] DataRootProvider RootProvider() const;
    [[nodiscard]] std::optional<JsonValue> ComposedData(std::string_view virtualPath) const;
    [[nodiscard]] std::optional<CompositionReport> CompositionOf(std::string_view virtualPath) const;

    void CommitEdit(DataDocument& document);
    void CancelEdit(DataDocument& document);
    void Validate(DataDocument& document);
    void Changed(DataDocument& document);
    // Moves on whenever what any data asset says may have changed.
    [[nodiscard]] std::uint64_t Revision() const { return Changes; }
    [[nodiscard]] bool Reload(DataDocument& document, std::string& error);
    // True when a push that was waiting reached a resident asset.
    [[nodiscard]] bool PushWaiting() { return Resident.PushWaiting(); }
    // Loads the document's asset now, so that what reads it next finds the working version.
    void Reach(const DataDocument& document) { Resident.Reach(document); }
    // The documents stay, and nothing they changed is kept loaded for them.
    void LetGoOfAssets() { Resident.LetGo(); }
    [[nodiscard]] const DataResidentState* ResidentStateOf(const DataDocument& document) const
    {
        return Resident.StateOf(document);
    }

    // Tokens name a registration for Unobserve.
    std::size_t OnChanged(ChangeObserver observer);
    std::size_t OnClosing(CloseObserver observer);
    void Unobserve(std::size_t token);

    void AppendChangedDocuments(std::vector<DocumentRef>& out) override;
    [[nodiscard]] DocumentSaveResult SaveDocument(std::string_view key) override;
    [[nodiscard]] bool SettleDocument(std::string_view key, ConflictChoice choice, std::string& error) override;
    void StepDocument(std::string_view key, DocumentStep step) override;
    void CancelDocumentEdits() override;
    void DiscardDocument(std::string_view key) override;
    [[nodiscard]] ExternalChange FileChangedOnDisk(const std::filesystem::path& file) override;
    [[nodiscard]] bool HoldsFile(const std::filesystem::path& file) const override;
    void LetGoOfUnshown(const std::filesystem::path& file) override;
    void FileMoved(const MovedFile& moved) override;

private:
    struct Entry
    {
        std::unique_ptr<DataDocument> Document;
        std::size_t Holders = 0;
    };

    [[nodiscard]] std::optional<std::size_t> IndexOf(std::string_view virtualPath) const;
    [[nodiscard]] std::optional<std::size_t> IndexOf(const DataDocument& document) const;
    [[nodiscard]] std::optional<std::size_t> IndexOfFile(const std::filesystem::path& file) const;
    [[nodiscard]] bool CloseDocument(std::size_t index, DirtyDisposition disposition, std::string& error);
    DataDocument* Adopt(std::unique_ptr<DataDocument> document);
    // The registry's record of a document whose file was just written or read.
    void RegisterFile(const DataDocument& document);
    [[nodiscard]] std::optional<DataDefinitionStaging> StageCurrent(std::string_view virtualPath, bool provenance) const;
    void Recompose(DataDocument& document);
    void RecomposeDependentsOf(const std::filesystem::path& file);

    RuntimeAssets& Assets;
    DocumentSourceSet& Sources;
    QueryProvider Queries;
    TagDeclarations* DeclaredTags = nullptr;
    DataResidentSync Resident;
    std::vector<Entry> Open_;
    std::vector<std::pair<std::size_t, ChangeObserver>> ChangeObservers;
    std::vector<std::pair<std::size_t, CloseObserver>> CloseObservers;
    std::size_t NextToken = 1;
    std::uint64_t Changes = 0;
};
