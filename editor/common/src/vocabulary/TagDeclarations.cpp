#include "vocabulary/TagDeclarations.h"

#include "data/DataDocument.h"
#include "data/DataDocumentStore.h"
#include "project/ProjectFileSteps.h"
#include "text/PathLeaf.h"
#include "vocabulary/ProjectVocabulary.h"

#include <core/json/JsonFormat.h>
#include <core/json/JsonParser.h>
#include <gameplay_tags/GameplayTagDeclarations.h>
#include <gameplay_tags/GameplayTagRegistry.h>

#include <algorithm>
#include <format>
#include <utility>

namespace
{
constexpr std::string_view kFirstFile = "asset://data/tags.sdata";

std::string StepLabel(std::string_view tag)
{
    return std::format("Declare {}", tag);
}

std::string NotDeclarations(std::string_view file)
{
    return std::format("{} does not list tags.", PathLeaf(file));
}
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
    if (ListedAt == Documents.Revision())
        return Listed;
    ListedAt = Documents.Revision();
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

std::string TagDeclarations::Declare(std::string_view tag, std::string_view file)
{
    const std::string name(tag);
    if (GameplayTagError error; !GameplayTagRegistry{}.RegisterTag(name, &error))
        return error.Message;
    if (std::ranges::find(Files(), file) == Files().end())
        return std::format("{} is not one of the project's tag files.", file);
    if (DataDocument* document = Documents.Find(file))
    {
        JsonValue root = document->CopyRoot();
        if (!AddTagDeclarations(root, std::span(&name, 1)))
            return IsDeclared(name) ? std::string() : NotDeclarations(file);
        document->BeginEdit();
        document->PreviewRoot(std::move(root));
        Documents.CommitEdit(*document);
        return {};
    }
    return FindProjectFile(Steps->ContentRoots(), file).has_value() ? DeclareInFile(name, file) : MakeFile(name, file);
}

std::string TagDeclarations::DeclareInFile(const std::string& tag, std::string_view file)
{
    std::optional<JsonValue> root = Documents.CurrentRoot(file);
    if (!root.has_value())
        return std::format("{} could not be read.", PathLeaf(file));
    if (!AddTagDeclarations(*root, std::span(&tag, 1)))
        return IsDeclared(tag) ? std::string() : NotDeclarations(file);
    return Steps->Rewrite(StepLabel(tag), file, JsonFormat(*root));
}

std::string TagDeclarations::MakeFile(const std::string& tag, std::string_view file)
{
    JsonValue::Object data;
    data.emplace_back("tags", JsonValue(JsonValue::Array{ JsonValue(tag) }));
    JsonValue::Object root;
    root.emplace_back("type", JsonValue(std::string(kGameplayTagDeclarationsType)));
    root.emplace_back("version", JsonValue(1.0));
    root.emplace_back("data", JsonValue(std::move(data)));
    const NewAssetFile made{ .AssetPath = std::string(file),
                             .Id = Steps->FreeIdAt(file),
                             .Text = JsonFormat(JsonValue(std::move(root))) };
    return Steps->Make(StepLabel(tag), std::span(&made, 1));
}
