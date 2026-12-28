#include "vocabulary/TagDeclarations.h"

#include "data/DataDocument.h"
#include "data/DataDocumentStore.h"
#include "project/ProjectFileSteps.h"
#include "text/PathLeaf.h"
#include "vocabulary/ProjectVocabulary.h"

#include <core/json/JsonFormat.h>
#include <gameplay_tags/GameplayTagDeclarations.h>
#include <gameplay_tags/GameplayTagRegistry.h>

#include <algorithm>
#include <format>
#include <utility>

namespace
{
constexpr std::string_view kFirstFile = "asset://data/tags.sdata";

} // namespace

bool AddTagDeclarations(JsonValue& root, std::span<const std::string> names)
{
    JsonValue* data = root.Find("data");
    if (data == nullptr || !data->IsObject())
        return false;
    JsonValue* tags = data->Find("tags");
    if (tags == nullptr)
    {
        data->AsObject().emplace_back("tags", JsonValue(JsonValue::Array{}));
        tags = &data->AsObject().back().second;
    }
    if (!tags->IsArray())
        return false;
    bool changed = false;
    for (const std::string& name : names)
    {
        const bool listed = std::ranges::any_of(tags->AsArray(), [&](const JsonValue& tag) {
            return tag.IsString() && tag.AsString() == name;
        });
        if (!listed)
        {
            tags->AsArray().emplace_back(name);
            changed = true;
        }
    }
    return changed;
}

TagDeclarations::TagDeclarations(ProjectVocabulary& vocabulary, DataDocumentStore& documents, ProjectFileSteps* files)
    : Vocabulary(vocabulary)
    , Documents(documents)
    , Steps(files)
{
    Observing[0] = Documents.OnChanged([this](const DataDocument& document, bool) {
        if (document.Subtype() != kGameplayTagDeclarationsType)
            return;
        // One in the trash declares nothing.
        if (Documents.IsRegistered(document.VirtualPath()))
            Documents.Reach(document);
        Vocabulary.Forget();
    });
    // Its unsaved names go with it.
    Observing[1] = Documents.OnClosing([this](const DataDocument& document) {
        if (document.Subtype() == kGameplayTagDeclarationsType && document.IsDirty())
            Vocabulary.Forget();
    });
}

TagDeclarations::~TagDeclarations()
{
    for (const std::size_t token : Observing)
        Documents.Unobserve(token);
}

bool TagDeclarations::IsDeclared(std::string_view tag) const
{
    const GameplayTagRegistry* tags = Vocabulary.Names().Names().TryGetResource<GameplayTagRegistry>();
    return tags != nullptr && tags->FindTag(tag).IsValid();
}

std::uint64_t TagDeclarations::Revision() const
{
    return Vocabulary.Revision();
}

const std::vector<std::string>& TagDeclarations::Files() const
{
    const FilesListed now{ .Documents = Documents.Revision(), .Vocabulary = Vocabulary.Revision() };
    if (ListedAt == now)
        return Listed;
    ListedAt = now;
    Listed.clear();
    if (Steps == nullptr)
        return Listed;
    Listed = Documents.DataAssetPaths(kGameplayTagDeclarationsType);
    // The engine's are not the project's to change.
    std::erase_if(Listed, [this](const std::string& path) {
        return !FindProjectFile(Steps->ContentRoots(), path).has_value();
    });
    if (Listed.empty())
        Listed.emplace_back(kFirstFile);
    return Listed;
}

std::string TagDeclarations::Declare(std::span<const std::string> tags, std::string_view file)
{
    if (Steps == nullptr)
        return "No project is open to declare a tag in.";
    for (const std::string& tag : tags)
        if (GameplayTagError error; !GameplayTagRegistry{}.RegisterTag(tag, &error))
            return error.Message;
    std::string refusal = Documents.IsRegistered(file) ? EditFile(tags, file) : MakeFile(tags, file);
    return refusal.empty() ? StillUndeclared(tags, file) : refusal;
}

std::string TagDeclarations::EditFile(std::span<const std::string> tags, std::string_view file)
{
    if (Documents.SubtypeOf(file) != kGameplayTagDeclarationsType)
        return std::format("{} does not list tags.", PathLeaf(file));
    if (!FindProjectFile(Steps->ContentRoots(), file).has_value())
        return std::format("{} is not one of the project's files.", file);
    std::string error;
    DataDocument* document = Documents.Open(file, error);
    if (document == nullptr)
        return error;
    JsonValue root = document->CopyRoot();
    if (!AddTagDeclarations(root, tags))
        return {};
    document->BeginEdit();
    document->PreviewRoot(std::move(root));
    Documents.CommitEdit(*document);
    return {};
}

std::string TagDeclarations::MakeFile(std::span<const std::string> tags, std::string_view file)
{
    JsonValue::Object data;
    data.emplace_back("tags", JsonValue(JsonValue::Array(tags.begin(), tags.end())));
    JsonValue::Object root;
    root.emplace_back("type", JsonValue(std::string(kGameplayTagDeclarationsType)));
    root.emplace_back("version", JsonValue(1.0));
    root.emplace_back("data", JsonValue(std::move(data)));
    const NewAssetFile made{ .AssetPath = std::string(file),
                             .Id = Steps->FreeIdAt(file),
                             .Text = JsonFormat(JsonValue(std::move(root))) };
    return Steps->Make(std::format("Make {}", PathLeaf(file)), std::span(&made, 1));
}

std::string TagDeclarations::StillUndeclared(std::span<const std::string> tags, std::string_view file) const
{
    const auto left = std::ranges::find_if(tags, [this](const std::string& tag) { return !IsDeclared(tag); });
    return left != tags.end() ? std::format("{} is still not declared: {} has a problem.", *left, PathLeaf(file))
                              : std::string();
}
