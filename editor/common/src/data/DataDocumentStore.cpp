#include "data/DataDocumentStore.h"

#include "data/DataAssetFiles.h"
#include "documents/DocumentSourceSet.h"
#include "project/ProjectFileSteps.h"
#include "properties/PropertyTree.h"
#include "properties/AssetCandidates.h"

#include <assets/cook/AssetFiles.h>
#include <assets/data/DataDefinitionStaging.h>
#include <assets/data/DataSourceScope.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetRegistry.h>
#include <core/assets/LooseFile.h>

#include <algorithm>
#include <format>
#include <system_error>

DataDocumentStore::DataDocumentStore(RuntimeAssets& assets, DocumentSourceSet& sources)
    : Assets(assets)
    , Sources(sources)
    , Resident(assets, RootProvider())
{
    Sources.AddSource(*this);
}

MeasuredNames DataDocumentStore::Measured() const
{
    return { Assets.CandidateOperations, Queries ? Queries() : nullptr };
}

DataDocumentStore::~DataDocumentStore()
{
    Sources.RemoveSource(*this);
}

DataDocument* DataDocumentStore::Open(std::string_view virtualPath, std::string& error)
{
    if (DataDocument* open = Find(virtualPath))
        return open;
    const AssetRecord* record = Assets.Registry.FindByPath(virtualPath);
    if (record == nullptr || record->Type != AssetType::Data)
    {
        error = std::format("'{}' is not a data asset registered in this project.", virtualPath);
        return nullptr;
    }
    const std::filesystem::path file = LooseFileOf(*record);
    if (file.empty())
    {
        error = std::format("'{}' is in a package, so it has no file to edit.", virtualPath);
        return nullptr;
    }
    std::unique_ptr<DataDocument> document =
        DataDocument::Open(file.string(), record->Path, Assets.DataTypes, Assets.DataSchemas, &error);
    if (document == nullptr)
        return nullptr;
    document->SetSourceRoots(RootProvider());
    Validate(*document);
    return Adopt(std::move(document));
}

DataDocument* DataDocumentStore::Create(std::string_view subtype, const std::filesystem::path& contentRoot,
                                        std::string_view relativePath, std::string& error, const JsonValue* data)
{
    const DataAssetTypeRegistration* type = Assets.DataTypes.Find(subtype);
    const DataSchema* schema = Assets.DataSchemas.Find(subtype);
    if (type == nullptr || schema == nullptr)
    {
        error = std::format("'{}' is not a subtype that can be created.", subtype);
        return nullptr;
    }
    if (contentRoot.empty() || relativePath.empty())
    {
        error = "Name the new asset's path under the project's content root.";
        return nullptr;
    }
    const std::string relative = NormalizeDataAssetPath(relativePath);
    const std::filesystem::path file = contentRoot / relative;
    const std::string virtualPath = DataAssetVirtualPath(relative);
    if (DataAssetPathTaken(Assets.Registry, file, virtualPath))
    {
        error = std::format("'{}' already exists; choose another name.", relative);
        return nullptr;
    }
    std::unique_ptr<DataDocument> document = DataDocument::Create(file, virtualPath, *type, *schema, data);
    document->SetSourceRoots(RootProvider());
    Validate(*document);
    if (!document->Save(&error))
        return nullptr;
    RegisterFile(*document);
    return Adopt(std::move(document));
}

void DataDocumentStore::RegisterFile(const DataDocument& document)
{
    ++Changes;
    (void)RegisterAssetFile(document.VirtualPath(), document.FilePath(), Assets.Registry, Assets.Assets.Kinds());
}

void DataDocumentStore::Hold(const DataDocument& document)
{
    if (const std::optional<std::size_t> index = IndexOf(document))
        ++Open_[*index].Holders;
}

bool DataDocumentStore::Release(const DataDocument& document, DirtyDisposition disposition, std::string& error)
{
    const std::optional<std::size_t> index = IndexOf(document);
    if (!index)
        return true;
    Entry& entry = Open_[*index];
    if (entry.Holders > 1)
    {
        --entry.Holders;
        return true;
    }
    return CloseDocument(*index, disposition, error);
}

bool DataDocumentStore::CloseDocument(std::size_t index, DirtyDisposition disposition, std::string& error)
{
    DataDocument& document = *Open_[index].Document;
    const bool changed = document.IsDirty() || document.IsEditing();
    if (changed && disposition == DirtyDisposition::Refuse)
    {
        error = std::format("'{}' has unsaved changes.", document.VirtualPath());
        return false;
    }
    if (changed && disposition == DirtyDisposition::Save)
    {
        const DocumentSaveResult saved = Sources.Save(RefOf(document));
        if (saved.Status == DocumentSaveStatus::Conflict || saved.Status == DocumentSaveStatus::Failed)
        {
            error = saved.Status == DocumentSaveStatus::Conflict
                ? std::format("'{}' changed on disk since it was read; settle that first.", document.VirtualPath())
                : saved.Error;
            return false;
        }
    }
    document.CancelEdit();
    const bool isDropped = document.IsDirty();
    if (isDropped)
        Resident.RestoreFromFile(document);
    else
        Resident.Forget(document);
    Sources.ForgetDocument(RefOf(document));
    // Every view drops its tab before the document goes.
    for (const auto& [token, observer] : CloseObservers)
        observer(document);
    const std::filesystem::path file = document.FilePath();
    Open_.erase(Open_.begin() + static_cast<std::ptrdiff_t>(index));
    ++Changes;
    if (isDropped)
        RecomposeDependentsOf(file);
    return true;
}

std::optional<std::size_t> DataDocumentStore::IndexOf(std::string_view virtualPath) const
{
    for (std::size_t index = 0; index < Open_.size(); ++index)
        if (Open_[index].Document->VirtualPath() == virtualPath)
            return index;
    return std::nullopt;
}

std::optional<std::size_t> DataDocumentStore::IndexOf(const DataDocument& document) const
{
    for (std::size_t index = 0; index < Open_.size(); ++index)
        if (Open_[index].Document.get() == &document)
            return index;
    return std::nullopt;
}

DataDocument* DataDocumentStore::Find(std::string_view virtualPath)
{
    const std::optional<std::size_t> index = IndexOf(virtualPath);
    return index ? Open_[*index].Document.get() : nullptr;
}

const DataDocument* DataDocumentStore::Find(std::string_view virtualPath) const
{
    const std::optional<std::size_t> index = IndexOf(virtualPath);
    return index ? Open_[*index].Document.get() : nullptr;
}

std::optional<std::size_t> DataDocumentStore::IndexOfFile(const std::filesystem::path& file) const
{
    std::error_code ec;
    for (std::size_t index = 0; index < Open_.size(); ++index)
        if (std::filesystem::equivalent(Open_[index].Document->FilePath(), file, ec))
            return index;
    return std::nullopt;
}

const DataSchema* DataDocumentStore::SchemaOf(const DataDocument& document) const
{
    return Assets.DataSchemas.Find(document.Subtype());
}

const DataSchema* DataDocumentStore::SchemaOf(std::string_view subtype) const
{
    return Assets.DataSchemas.Find(subtype);
}

const DataAssetTypeRegistry& DataDocumentStore::Types() const
{
    return Assets.DataTypes;
}

std::shared_ptr<const AssetCatalog> DataDocumentStore::CatalogSnapshot() const
{
    return Assets.Registry.CatalogSnapshot();
}

AssetRef DataDocumentStore::Current(AssetRef ref) const
{
    return Assets.Registry.Current(std::move(ref));
}

bool DataDocumentStore::IsRegistered(std::string_view virtualPath) const
{
    return Assets.Registry.Contains(virtualPath);
}

std::string DataDocumentStore::SubtypeOf(std::string_view virtualPath) const
{
    if (const DataDocument* open = Find(virtualPath))
        return open->Subtype();
    const AssetRecord* record = Assets.Registry.FindByPath(virtualPath);
    return record != nullptr ? record->Data.Subtype : std::string();
}

bool DataDocumentStore::IsAbstract(std::string_view virtualPath) const
{
    if (const DataDocument* open = Find(virtualPath))
        return IsAbstractDataDefinition(open->Root());
    const AssetRecord* record = Assets.Registry.FindByPath(virtualPath);
    return record != nullptr && record->Data.Abstract;
}

std::optional<JsonValue> DataDocumentStore::CurrentRoot(std::string_view virtualPath) const
{
    return ReadRoot(virtualPath).Root;
}

DataSourceRoot DataDocumentStore::ReadRoot(std::string_view virtualPath) const
{
    if (const DataDocument* open = Find(virtualPath))
        return { open->Root(), {} };
    return ReadDataSource(Assets.Registry.FindByPath(virtualPath));
}

DataRootProvider DataDocumentStore::RootProvider() const
{
    return [this](std::string_view path) { return ReadRoot(path); };
}

std::optional<DataDefinitionStaging> DataDocumentStore::StageCurrent(std::string_view virtualPath,
                                                                     bool provenance) const
{
    const std::optional<JsonValue> root = CurrentRoot(virtualPath);
    if (!root.has_value())
        return std::nullopt;
    DataSourceScope sources(RootProvider());
    const AssetCatalog noAssets;
    return StageDataDefinition(*root, DataDefinitionContext{ .Types = Assets.DataTypes,
                                                             .Schemas = &Assets.DataSchemas,
                                                             .Catalog = noAssets,
                                                             .Read = sources.Reader(),
                                                             .Asset = virtualPath,
                                                             .Provenance = provenance });
}

std::optional<JsonValue> DataDocumentStore::ComposedData(std::string_view virtualPath) const
{
    std::optional<DataDefinitionStaging> staged = StageCurrent(virtualPath, false);
    if (!staged || !staged->Data.IsObject())
        return std::nullopt;
    return std::move(staged->Data);
}

std::optional<CompositionReport> DataDocumentStore::CompositionOf(std::string_view virtualPath) const
{
    std::optional<DataDefinitionStaging> staged = StageCurrent(virtualPath, true);
    if (!staged || !staged->Composed)
        return std::nullopt;
    return std::move(staged->Composition);
}

std::vector<std::string> DataDocumentStore::DataAssetPaths(std::string_view subtype, DataAbstractPaths abstract) const
{
    std::vector<std::string> paths;
    for (const auto& [path, record] : Assets.Registry.Records())
    {
        if (record.Type != AssetType::Data || (!subtype.empty() && SubtypeOf(path) != subtype))
            continue;
        if (abstract == DataAbstractPaths::Exclude && IsAbstract(path))
            continue;
        paths.push_back(path);
    }
    std::ranges::sort(paths);
    return paths;
}

std::vector<std::string> DataDocumentStore::AssetPaths(AssetType type, std::string_view dataSubtype) const
{
    if (type == AssetType::Data)
        return DataAssetPaths(dataSubtype);
    std::vector<std::string> paths;
    for (AssetCandidate& candidate : FindAssetCandidates(Assets.Registry, type, dataSubtype))
        paths.push_back(std::move(candidate.Path));
    return paths;
}

std::vector<std::string> DataDocumentStore::AssetPathsFor(const std::vector<PropertyNode>& rows,
                                                          std::string_view key) const
{
    const PropertyNode* row = FindProperty(rows, key);
    return row != nullptr && row->Descriptor.Kind == PropertyKind::Asset
        ? AssetPaths(row->Descriptor.Asset, row->Descriptor.DataSubtype)
        : std::vector<std::string>{};
}

void DataDocumentStore::CommitEdit(DataDocument& document)
{
    if (!document.IsEditing())
        return;
    document.CommitEdit();
    Changed(document);
}

void DataDocumentStore::CancelEdit(DataDocument& document)
{
    if (!document.IsEditing())
        return;
    document.CancelEdit();
    Changed(document);
}

void DataDocumentStore::Validate(DataDocument& document)
{
    document.Validate(Assets.DataTypes, Assets.DataSchemas);
}

void DataDocumentStore::Changed(DataDocument& document)
{
    Recompose(document);
    for (const Entry& entry : Open_)
    {
        DataDocument& dependent = *entry.Document;
        const std::vector<std::string>& sources = dependent.CompositionSources();
        if (&dependent != &document && std::ranges::find(sources, document.VirtualPath()) != sources.end())
            Recompose(dependent);
    }
}

void DataDocumentStore::Recompose(DataDocument& document)
{
    ++Changes;
    Validate(document);
    const bool residentChanged = Resident.Push(document);
    for (const auto& [token, observer] : ChangeObservers)
        observer(document, residentChanged);
}

bool DataDocumentStore::Reload(DataDocument& document, std::string& error)
{
    CancelEdit(document);
    if (document.IsDirty())
    {
        error = "Reload refused: undo or save local edits first.";
        return false;
    }
    if (!document.Reload(Assets.DataTypes, Assets.DataSchemas, &error))
        return false;
    Sources.ForgetDocument(RefOf(document));
    Resident.Forget(document);
    Changed(document);
    return true;
}

std::size_t DataDocumentStore::OnChanged(ChangeObserver observer)
{
    ChangeObservers.emplace_back(NextToken, std::move(observer));
    return NextToken++;
}

std::size_t DataDocumentStore::OnClosing(CloseObserver observer)
{
    CloseObservers.emplace_back(NextToken, std::move(observer));
    return NextToken++;
}

void DataDocumentStore::Unobserve(std::size_t token)
{
    std::erase_if(ChangeObservers, [token](const auto& entry) { return entry.first == token; });
    std::erase_if(CloseObservers, [token](const auto& entry) { return entry.first == token; });
}

void DataDocumentStore::AppendChangedDocuments(std::vector<DocumentRef>& out)
{
    // One whose file a step put away is there only for a redo.
    for (const Entry& entry : Open_)
        if ((entry.Document->IsDirty() || entry.Document->IsEditing()) && !IsTrashedAsset(entry.Document->VirtualPath()))
            out.push_back(RefOf(*entry.Document));
}

DocumentSaveResult DataDocumentStore::SaveDocument(std::string_view key)
{
    DataDocument* document = Find(key);
    if (document == nullptr)
        return { {}, DocumentSaveStatus::Failed, "That document is not open." };
    const bool wasEditing = document->IsEditing();
    std::string error;
    const bool saved = document->Save(&error);
    if (wasEditing)
        Changed(*document);
    if (!saved)
        return { {}, document->IsExternallyModified() ? DocumentSaveStatus::Conflict : DocumentSaveStatus::Failed,
                 std::move(error) };
    RegisterFile(*document);
    return { {}, document->IsSemanticallyValid() ? DocumentSaveStatus::Saved : DocumentSaveStatus::SavedWithProblems,
             {} };
}

bool DataDocumentStore::SettleDocument(std::string_view key, ConflictChoice choice, std::string& error)
{
    DataDocument* document = Find(key);
    if (document == nullptr)
    {
        error = "That document is not open.";
        return false;
    }
    const bool settled = choice == ConflictChoice::KeepMine
        ? document->SaveOverFile(&error)
        : document->AdoptFileVersion(Assets.DataTypes, Assets.DataSchemas, &error);
    if (!settled)
        return false;
    RegisterFile(*document);
    if (choice != ConflictChoice::KeepMine)
        Changed(*document);
    return true;
}

void DataDocumentStore::StepDocument(std::string_view key, DocumentStep step)
{
    DataDocument* document = Find(key);
    if (document == nullptr)
        return;
    step == DocumentStep::Undo ? document->Undo() : document->Redo();
    Changed(*document);
}

void DataDocumentStore::CancelDocumentEdits()
{
    for (const Entry& entry : Open_)
        CancelEdit(*entry.Document);
}

void DataDocumentStore::DiscardDocument(std::string_view key)
{
    std::string error;
    if (const std::optional<std::size_t> index = IndexOf(key))
        (void)CloseDocument(*index, DirtyDisposition::Discard, error);
}

ExternalChange DataDocumentStore::FileChangedOnDisk(const std::filesystem::path& file)
{
    ++Changes;
    std::error_code ec;
    for (const Entry& entry : Open_)
    {
        DataDocument& document = *entry.Document;
        if (!std::filesystem::equivalent(document.FilePath(), file, ec))
            continue;
        if (!document.IsExternallyModified())
            return ExternalChange::Adopted; // its own write
        if (document.IsDirty() || document.IsEditing())
            return ExternalChange::Held;
        // Taken as one step, so the version before it is an undo away.
        std::string error;
        if (document.AdoptFileVersion(Assets.DataTypes, Assets.DataSchemas, &error))
        {
            RegisterFile(document);
            Changed(document);
        }
        return ExternalChange::Adopted;
    }
    RecomposeDependentsOf(file);
    return ExternalChange::NotOpen;
}

void DataDocumentStore::RecomposeDependentsOf(const std::filesystem::path& file)
{
    std::error_code ec;
    const auto isFile = [&](const std::string& source) {
        const AssetRecord* record = Assets.Registry.FindByPath(source);
        return record != nullptr && std::filesystem::equivalent(LooseFileOf(*record), file, ec);
    };
    for (const Entry& entry : Open_)
        if (std::ranges::any_of(entry.Document->CompositionSources(), isFile))
            Recompose(*entry.Document);
}

bool DataDocumentStore::HoldsFile(const std::filesystem::path& file) const
{
    return IndexOfFile(file).has_value();
}

void DataDocumentStore::LetGoOfUnshown(const std::filesystem::path& file)
{
    const std::optional<std::size_t> index = IndexOfFile(file);
    std::string unsaved;
    if (index && Open_[*index].Holders == 0)
        (void)CloseDocument(*index, DirtyDisposition::Refuse, unsaved);
}

void DataDocumentStore::FileMoved(const MovedFile& moved)
{
    ++Changes;
    for (const Entry& entry : Open_)
    {
        DataDocument& document = *entry.Document;
        if (document.VirtualPath() != moved.FromAsset)
            continue;
        document.MoveTo(moved.To, moved.ToAsset);
        Sources.Rekey({ this, moved.FromAsset }, moved.ToAsset);
        Changed(document);
        return;
    }
}

DataDocument* DataDocumentStore::Adopt(std::unique_ptr<DataDocument> document)
{
    // Its path read when it steps: the file may have moved since.
    document->ObserveSteps([this, held = document.get()] { Sources.Record({ this, held->VirtualPath() }); });
    Open_.push_back(Entry{ std::move(document), 0 });
    return Open_.back().Document.get();
}
