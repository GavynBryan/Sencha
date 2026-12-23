#include "CookStepCache.h"

#include "CookArtifactPaths.h"
#include "CookArtifactTransaction.h"
#include "CookGraph.h"

#include <core/assets/AssetPath.h>
#include <core/hash/ContentHash.h>
#include <core/io/FileBytes.h>
#include <core/json/JsonParser.h>
#include <core/json/JsonStringify.h>

#include <algorithm>
#include <cstddef>
#include <format>
#include <functional>
#include <ranges>
#include <system_error>
#include <utility>

namespace
{
    std::string StateFolder(std::string_view sourceRel)
    {
        return std::format("{}/{:016x}", kCookStateRoot, HashBytes64(sourceRel));
    }

    std::string KeptStepFolder(std::string_view sourceRel, std::string_view stepId, std::uint64_t fingerprint)
    {
        return std::format("{}/{}/{:016x}", StateFolder(sourceRel), stepId, fingerprint);
    }

    constexpr const char* kKeptStepFileName = "step.json";
    constexpr const char* kStateSourceFileName = "source.txt";

    // The step a folder says it keeps, when this build would still use it.
    std::optional<CookStepReceipt> ReadKeptStep(const std::filesystem::path& folder)
    {
        const std::optional<JsonValue> kept = JsonParseFile(folder / kKeptStepFileName);
        CookStepReceipt step;
        if (!kept || !ReadCookStepReceipt(*kept, step))
            return std::nullopt;
        const CookStepDefinition* definition = FindDocumentCookStep(step.StepId);
        return definition != nullptr && step.Version == definition->Version ? std::optional(std::move(step))
                                                                            : std::nullopt;
    }

    std::vector<std::filesystem::path> FoldersIn(const std::filesystem::path& parent)
    {
        std::vector<std::filesystem::path> folders;
        std::error_code ec;
        for (std::filesystem::directory_iterator it(parent, ec), end; !ec && it != end; it.increment(ec))
            if (std::error_code kind; it->is_directory(kind))
                folders.push_back(it->path());
        return folders;
    }

    bool ReceiptArtifactsMatch(const std::filesystem::path& assetsRoot,
                               const CookStepReceipt& receipt)
    {
        for (const CookedArtifact& artifact : receipt.Artifacts)
        {
            const std::filesystem::path path = assetsRoot / artifact.FileRelPath;
            std::error_code ec;
            if (!std::filesystem::exists(path, ec))
                return false;
            std::uint64_t actual = 0;
            if (!HashFileContents(path.generic_string(), actual)
                || actual != artifact.ContentHash)
                return false;
        }
        return true;
    }

    bool CopyFile(const std::filesystem::path& source,
                  const std::filesystem::path& destination,
                  std::string* error)
    {
        std::error_code ec;
        std::filesystem::create_directories(destination.parent_path(), ec);
        std::filesystem::copy_file(source, destination,
                                   std::filesystem::copy_options::overwrite_existing, ec);
        if (!ec)
            return true;
        if (error != nullptr)
            *error = "could not copy cook artifact '" + source.generic_string()
                + "' to '" + destination.generic_string() + "'";
        return false;
    }

    constexpr std::string_view kDecalsOnNothing = "decals_on_nothing";
    constexpr std::string_view kCrowdedDecalOrders = "crowded_decal_orders";

    template <typename Number>
    void ReadNumbers(const JsonValue& metadata, std::string_view field, std::vector<Number>& numbers)
    {
        const JsonValue* list = metadata.Find(field);
        if (list == nullptr || !list->IsArray())
            return;
        for (const JsonValue& number : list->AsArray())
            if (number.IsNumber())
                numbers.push_back(static_cast<Number>(number.AsNumber()));
    }

    // An empty list is left out.
    template <typename Number>
    void WriteNumbers(JsonValue::Object& metadata, std::string_view field, const std::vector<Number>& numbers)
    {
        if (numbers.empty())
            return;
        JsonValue::Array list;
        for (const Number number : numbers)
            list.push_back(JsonValue(static_cast<double>(number)));
        metadata.emplace_back(std::string(field), JsonValue(std::move(list)));
    }
}

std::filesystem::path DocumentCookReceiptPath(
    const std::filesystem::path& assetsRoot, std::string_view sourceRel, std::string_view target)
{
    return assetsRoot / StateFolder(sourceRel) / std::format("{:016x}.json", HashBytes64(target));
}

bool CookedSourceArtifactsMatch(const std::filesystem::path& assetsRoot,
                                const CookedSourceEntry& entry)
{
    for (const CookedArtifact& artifact : entry.Artifacts)
    {
        const std::filesystem::path path = assetsRoot / artifact.FileRelPath;
        std::error_code ec;
        if (!std::filesystem::exists(path, ec))
            return false;
        if (artifact.ContentHash != 0)
        {
            std::uint64_t actual = 0;
            if (!HashFileContents(path.generic_string(), actual)
                || actual != artifact.ContentHash)
                return false;
        }
    }
    return true;
}

std::optional<CookStepReceipt> FindReusableCookStep(
    const std::filesystem::path& assetsRoot,
    std::string_view sourceRel,
    std::string_view stepId,
    std::uint64_t fingerprint)
{
    std::optional<CookStepReceipt> step = ReadKeptStep(assetsRoot / KeptStepFolder(sourceRel, stepId, fingerprint));
    if (!step || step->StepId != stepId || step->InputFingerprint != fingerprint
        || !ReceiptArtifactsMatch(assetsRoot, *step))
        return std::nullopt;
    return step;
}

void MarkKeptStepUsed(const std::filesystem::path& assetsRoot, std::string_view sourceRel, std::string_view stepId,
                      std::uint64_t fingerprint)
{
    std::error_code ec;
    std::filesystem::last_write_time(assetsRoot / KeptStepFolder(sourceRel, stepId, fingerprint) / kKeptStepFileName,
                                     std::filesystem::file_time_type::clock::now(), ec);
}

std::size_t DeleteSurplusKeptSteps(const std::filesystem::path& stateFolder)
{
    using LastUsed = std::pair<std::filesystem::file_time_type, std::filesystem::path>;
    std::vector<std::filesystem::path> unused;
    std::error_code ec;
    for (const std::filesystem::path& step : FoldersIn(stateFolder))
    {
        std::vector<LastUsed> usable;
        for (const std::filesystem::path& bake : FoldersIn(step))
            if (ReadKeptStep(bake))
                usable.emplace_back(std::filesystem::last_write_time(bake / kKeptStepFileName, ec), bake);
            else
                unused.push_back(bake);
        std::ranges::sort(usable, std::greater{});
        for (const LastUsed& bake : usable | std::views::drop(kMaxKeptBakes))
            unused.push_back(bake.second);
    }
    std::size_t deleted = 0;
    for (const std::filesystem::path& bake : unused)
        if (const std::uintmax_t files = std::filesystem::remove_all(bake, ec); !ec)
            deleted += files;
    return deleted;
}

std::filesystem::path CookStateFolder(const std::filesystem::path& assetsRoot, std::string_view sourceRel)
{
    return assetsRoot / StateFolder(sourceRel);
}

bool NameCookState(const std::filesystem::path& assetsRoot, std::string_view sourceRel,
                   CookArtifactTransaction& transaction)
{
    return WriteFileText(transaction.Stage(CookStateFolder(assetsRoot, sourceRel) / kStateSourceFileName), sourceRel);
}

std::optional<std::string> SourceOfCookState(const std::filesystem::path& stateFolder)
{
    std::vector<std::byte> bytes;
    if (!ReadFileBytes(stateFolder / kStateSourceFileName, bytes))
        return std::nullopt;
    return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}

bool KeepCookStep(
    CookStepReceipt step,
    const std::filesystem::path& assetsRoot,
    std::string_view sourceRel,
    CookArtifactTransaction& transaction,
    std::string* error)
{
    const std::string folder = KeptStepFolder(sourceRel, step.StepId, step.InputFingerprint);
    for (CookedArtifact& artifact : step.Artifacts)
    {
        const std::filesystem::path published = transaction.Stage(assetsRoot / artifact.FileRelPath);
        artifact.FileRelPath = folder + "/" + std::filesystem::path(artifact.FileRelPath).filename().generic_string();
        const std::filesystem::path kept = transaction.Stage(assetsRoot / artifact.FileRelPath);
        if (!CopyFile(published, kept, error))
            return false;
        if (!HashFileContents(kept.generic_string(), artifact.ContentHash))
        {
            if (error != nullptr)
                *error = "could not fingerprint staged cook artifact '" + kept.generic_string() + "'";
            return false;
        }
    }
    const std::filesystem::path record = transaction.Stage(assetsRoot / folder / kKeptStepFileName);
    if (WriteFileText(record, JsonStringify(WriteCookStepReceipt(step), true)))
        return true;
    if (error != nullptr)
        *error = "could not write cook step '" + record.generic_string() + "'";
    return false;
}

bool RestoreCookStepArtifacts(
    const CookStepReceipt& receipt,
    const std::filesystem::path& assetsRoot,
    std::string_view stem,
    CookArtifactTransaction& transaction,
    std::vector<CookedArtifact>& publicArtifacts,
    std::unordered_set<std::string>& generatedPaths,
    std::vector<std::string>& materialRefs,
    bool sceneReference,
    std::string* error)
{
    for (const CookedArtifact& cached : receipt.Artifacts)
    {
        if (!cached.Path.starts_with(kAssetPathPrefix))
        {
            if (error != nullptr)
                *error = "cached step artifact has an invalid asset path";
            return false;
        }
        const std::string relative = DocumentArtifactRel(
            stem, std::filesystem::path(ContentRelativePath(cached.Path)).filename().generic_string());
        const std::string assetPath = AssetPathOf(relative);
        const std::filesystem::path active = assetsRoot / ".cooked" / relative;
        if (!CopyFile(assetsRoot / cached.FileRelPath,
                      transaction.Stage(active), error))
            return false;
        publicArtifacts.push_back(CookedArtifact{
            assetPath, ".cooked/" + relative, cached.Type, cached.ContentHash });
        if (sceneReference)
        {
            generatedPaths.insert(assetPath);
            materialRefs.push_back(assetPath);
        }
    }
    return true;
}

void RestoreDocumentCookResultMetadata(
    const JsonValue& metadata, DocumentCookResult& result)
{
    const auto number = [&metadata](const char* field) -> double
    {
        const JsonValue* value = metadata.Find(field);
        return value != nullptr && value->IsNumber() ? value->AsNumber() : 0.0;
    };
    result.CellCount = static_cast<std::size_t>(number("cell_count"));
    result.DirectLightCount = static_cast<std::size_t>(number("direct_light_count"));
    result.ProbeVolumeCount = static_cast<std::size_t>(number("probe_volume_count"));
    result.ProbeCount = static_cast<std::size_t>(number("probe_count"));
    result.LightmapAtlasWidth = static_cast<std::uint32_t>(number("atlas_width"));
    result.LightmapAtlasHeight = static_cast<std::uint32_t>(number("atlas_height"));
    result.EffectiveLuxelSize = static_cast<float>(number("effective_luxel_size"));
    ReadNumbers(metadata, kDecalsOnNothing, result.DecalsOnNothing);
    ReadNumbers(metadata, kCrowdedDecalOrders, result.CrowdedDecalOrders);
}

JsonValue DocumentCookResultMetadata(const DocumentCookResult& result)
{
    JsonValue::Object metadata{
        { "cell_count", JsonValue(static_cast<double>(result.CellCount)) },
        { "direct_light_count", JsonValue(static_cast<double>(result.DirectLightCount)) },
        { "probe_volume_count", JsonValue(static_cast<double>(result.ProbeVolumeCount)) },
        { "probe_count", JsonValue(static_cast<double>(result.ProbeCount)) },
        { "atlas_width", JsonValue(static_cast<double>(result.LightmapAtlasWidth)) },
        { "atlas_height", JsonValue(static_cast<double>(result.LightmapAtlasHeight)) },
        { "effective_luxel_size", JsonValue(result.EffectiveLuxelSize) },
    };
    WriteNumbers(metadata, kDecalsOnNothing, result.DecalsOnNothing);
    WriteNumbers(metadata, kCrowdedDecalOrders, result.CrowdedDecalOrders);
    return JsonValue(std::move(metadata));
}
