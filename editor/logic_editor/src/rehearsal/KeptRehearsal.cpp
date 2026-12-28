#include "rehearsal/KeptRehearsal.h"

#include "json/JsonObjectEdit.h"
#include "rehearsal/RehearsalStage.h"

#include <core/assets/AssetRefCodec.h>
#include <core/assets/AssetRegistry.h>
#include <core/json/JsonEquals.h>
#include <core/json/JsonParser.h>
#include <core/json/JsonStringify.h>
#include <core/json/JsonWholeNumber.h>
#include <logic/graph/LogicGraphRecording.h>
#include <recording/PlayRecordingReader.h>

#include <algorithm>
#include <format>
#include <tuple>
#include <utility>

namespace
{
JsonValue GraphReference(const std::string& path, const AssetRegistry& assets)
{
    return AssetRefToJson(assets.Current(AssetRef{ .Type = AssetType::Data, .Path = path }));
}

JsonValue DeedJson(const RehearsedDeed& deed, const std::string& graph, const AssetRegistry& assets)
{
    JsonValue json(JsonValue::Object{ { "tick", JsonValue(static_cast<double>(deed.Tick)) }, { "did", JsonValue(deed.Did) } });
    if (!deed.At.empty())
        SetMember(json, "at", JsonValue(deed.At));
    if (deed.Verb)
    {
        SetMember(json, "of", JsonValue(deed.Verb->Name));
        SetMember(json, "given", JsonValue(deed.Verb->Given.value_or("")));
    }
    else if (deed.Asset.empty())
        SetMember(json, "by_person", JsonValue(true));
    else if (deed.Asset != graph)
        SetMember(json, "graph", GraphReference(deed.Asset, assets));
    if (!deed.Label.empty())
        SetMember(json, "label", JsonValue(deed.Label));
    if (!deed.Each.IsNull())
        SetMember(json, "each", deed.Each);
    if (deed.Failed)
        SetMember(json, "failed", JsonValue(true));
    return json;
}

std::optional<RehearsedDeed> ReadDeed(const JsonValue& json, const std::string& graph)
{
    const JsonValue* tick = json.Find("tick");
    const std::optional<std::uint64_t> at = tick != nullptr ? JsonWholeNumber<std::uint64_t>(*tick) : std::nullopt;
    RehearsedDeed deed{ .Tick = at.value_or(0),
                        .Label = ReadMemberString(json, "label"),
                        .At = ReadMemberString(json, "at"),
                        .Did = ReadMemberString(json, "did"),
                        .Failed = IsJsonTrue(json.Find("failed")) };
    if (!at || deed.Did.empty())
        return std::nullopt;
    if (const std::string verb = ReadMemberString(json, "of"); !verb.empty())
        deed.Verb = RehearsedCall{ .Name = verb, .Given = ReadMemberString(json, "given") };
    else if (!IsJsonTrue(json.Find("by_person")))
        // ResolveAssetRefs has put its path in place of the reference.
        deed.Asset = json.Find("graph") != nullptr ? ReadMemberString(json, "graph") : graph;
    if (const JsonValue* each = json.Find("each"))
        deed.Each = *each;
    return deed;
}

std::string DeedText(const RehearsedDeed& deed, double tickSeconds, std::string_view where = {})
{
    const std::string_view who = !deed.At.empty() ? std::string_view(deed.At)
        : deed.Asset.empty() && !deed.Verb        ? "you"
                                                  : "the graph";
    return std::format("{}{}{} {}{}{} at {:.3f} s", who, where,
                       deed.Each.IsNull() ? "" : std::format(" {}", JsonStringify(deed.Each)), deed.Did,
                       deed.Verb ? std::format(" for {}", deed.Verb->Text()) : "", deed.Failed ? " (failed)" : "", static_cast<double>(deed.Tick) * tickSeconds);
}

// Which graph did it, and which use of that.
std::string PlaceText(const RehearsedDeed& deed)
{
    return std::format(" in {}, {}", deed.Label.empty() ? "itself" : deed.Label, deed.Asset);
}
} // namespace

bool operator==(const RehearsedDeed& a, const RehearsedDeed& b)
{
    return std::tie(a.Tick, a.Asset, a.Label, a.At, a.Did, a.Failed, a.Verb)
            == std::tie(b.Tick, b.Asset, b.Label, b.At, b.Did, b.Failed, b.Verb)
        && JsonEquals(a.Each, b.Each);
}

std::vector<RehearsedDeed> RehearsedDeedsIn(const PlayRecordingReader& recording)
{
    std::vector<RehearsedDeed> deeds;
    for (const PlayRecord& record : recording.Records())
    {
        const PlayLane& lane = recording.Lanes()[record.Lane];
        const JsonValue more(record.More);
        RehearsedDeed deed{ .Tick = record.Tick, .Asset = lane.Asset, .Label = lane.Label, .At = record.At,
                            .Did = record.Did, .Failed = IsJsonTrue(more.Find(LogicGraphRecordMember::kFailed)) };
        if (const JsonValue* each = more.Find(LogicGraphRecordMember::kEach))
            deed.Each = *each;
        const bool isVerb = lane.Kind == kRehearsedVerbLane;
        if (isVerb)
            deed.Verb = RehearsedCall{ .Name = std::string(more.TextOr(kRehearsedVerbOf)),
                                       .Given = std::string(more.TextOr(kRehearsedVerbGiven)) };
        if (isVerb || lane.Kind == kLogicGraphLane || (lane.Kind == kRehearsalLane && deed.Failed))
            deeds.push_back(std::move(deed));
    }
    return deeds;
}

std::string WhyNotWhole(const PlayRecordingReader& recording)
{
    if (!recording.CutShort().empty())
        return std::format("It did more than a recording holds: {}", recording.CutShort());
    if (recording.Lost() != 0)
        return std::format("It did so much in one tick that {} things were not recorded.", recording.Lost());
    return {};
}

std::string FirstDifference(const std::vector<RehearsedDeed>& expected, const std::vector<RehearsedDeed>& did,
                            double tickSeconds)
{
    const auto [wanted, got] = std::ranges::mismatch(expected, did);
    if (wanted == expected.end() && got == did.end())
        return {};
    if (got == did.end())
        return std::format("{}: this did not happen", DeedText(*wanted, tickSeconds));
    if (wanted == expected.end())
        return std::format("{}: nothing more was expected", DeedText(*got, tickSeconds));
    const bool areBothOfGraphs = !got->Asset.empty() && !wanted->Asset.empty();
    const bool isElsewhere = areBothOfGraphs && (got->Asset != wanted->Asset || got->Label != wanted->Label);
    return std::format("{}, where {} was expected", DeedText(*got, tickSeconds, isElsewhere ? PlaceText(*got) : ""),
                       DeedText(*wanted, tickSeconds, isElsewhere ? PlaceText(*wanted) : ""));
}

std::string KeptRehearsalText(const KeptRehearsal& kept, const AssetRegistry& assets)
{
    JsonValue root(JsonValue::Object{ { "type", JsonValue(std::string(kKeptRehearsalType)) },
                                      { "version", JsonValue(kKeptRehearsalVersion) } });
    const JsonValue script = RehearsalScriptJson(kept.Script);
    for (const auto& [key, value] : script.AsObject())
        SetMember(root, key, value);
    SetMember(root, "graph", GraphReference(kept.Script.Graph, assets));
    JsonValue::Array expects;
    for (const RehearsedDeed& deed : kept.Expects)
        expects.push_back(DeedJson(deed, kept.Script.Graph, assets));
    SetMember(root, "expects", JsonValue(std::move(expects)));
    return JsonStringify(root, /*pretty*/ true) + "\n";
}

std::optional<KeptRehearsal> ParseKeptRehearsal(std::string_view text, const AssetRegistry& assets, std::string& error)
{
    const std::optional<JsonValue> json = JsonParse(text);
    if (!json || ReadMemberString(*json, "type") != kKeptRehearsalType)
    {
        error = "This is no kept rehearsal.";
        return std::nullopt;
    }
    const JsonValue* version = json->Find("version");
    if (version == nullptr || !version->IsNumber() || version->AsNumber() != kKeptRehearsalVersion)
    {
        error = std::format("This editor reads version {} of a kept rehearsal.", kKeptRehearsalVersion);
        return std::nullopt;
    }
    const JsonValue root = ResolveAssetRefs(*json, *assets.CatalogSnapshot());
    KeptRehearsal kept;
    std::vector<std::string> problems;
    if (!ReadRehearsalScript(root, kept.Script, problems))
    {
        error = problems.front();
        return std::nullopt;
    }
    const JsonValue* expects = root.Find("expects");
    if (expects == nullptr || !expects->IsArray())
    {
        error = "'expects' lists what the graph did.";
        return std::nullopt;
    }
    for (const JsonValue& entry : expects->AsArray())
    {
        std::optional<RehearsedDeed> deed = ReadDeed(entry, kept.Script.Graph);
        if (!deed)
        {
            error = std::format("What it expects, entry {}: this has no 'tick' or no 'did'.", kept.Expects.size() + 1);
            return std::nullopt;
        }
        kept.Expects.push_back(std::move(*deed));
    }
    return kept;
}
