#include <recording/PlayRecordingReader.h>

#include <core/json/JsonParser.h>
#include <core/json/JsonStringify.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <optional>
#include <utility>

namespace
{
std::optional<std::uint64_t> WholeNumberIn(const JsonValue& line, std::string_view name)
{
    // Past this a double no longer tells one whole number from the next.
    constexpr double kMostWhole = 9007199254740992.0;
    const JsonValue* value = line.Find(name);
    if (value == nullptr || !value->IsNumber() || !(value->AsNumber() >= 0.0) || value->AsNumber() > kMostWhole
        || std::floor(value->AsNumber()) != value->AsNumber())
        return std::nullopt;
    return static_cast<std::uint64_t>(value->AsNumber());
}

std::string TextIn(const JsonValue& line, std::string_view name)
{
    return std::string(line.TextOr(name));
}

std::string DescribeValue(const JsonValue& value)
{
    if (value.IsString())
        return value.AsString();
    if (value.IsNumber())
        return std::format("{:.6g}", value.AsNumber());
    if (!value.IsObject())
        return JsonStringify(value);
    std::string text;
    for (const auto& [name, held] : value.AsObject())
        text += std::format("{}{} {}", text.empty() ? "" : " ", name, DescribeValue(held));
    return std::format("({})", text);
}
} // namespace

void PlayRecordingReader::Read(std::string_view added)
{
    while (Refused.empty())
    {
        const std::size_t end = added.find('\n');
        if (end == std::string_view::npos)
            break;
        Take(added.substr(0, end));
        added.remove_prefix(end + 1);
        EndLine();
    }
    if (Refused.empty())
        Take(added);
}

void PlayRecordingReader::Take(std::string_view part)
{
    IsTooLong = IsTooLong || Unfinished.size() + part.size() > kLongestPlayRecordingLine;
    if (IsTooLong)
        Unfinished.clear();
    else
        Unfinished += part;
}

void PlayRecordingReader::EndLine()
{
    std::string line = std::exchange(Unfinished, {});
    if (line.ends_with('\r'))
        line.pop_back();
    const bool isPassedOver = std::exchange(IsTooLong, false);
    if (isPassedOver && Begun)
        ++OtherLines;
    else if (isPassedOver || !line.empty())
        ReadLine(line);
}

void PlayRecordingReader::ReadLine(std::string_view line)
{
    if (LanesRead.size() + RecordsRead.size() >= Most)
    {
        CutShortBy = std::format("it holds more than the {} things that are read of one", Most);
        return;
    }
    const std::optional<JsonValue> read = JsonParse(line);
    if (!Begun)
        return ReadHeader(read.value_or(JsonValue()));
    if (!read || !read->IsObject())
        ++OtherLines;
    else if (ReadRecord(*read) || ReadLane(*read))
        return;
    else if (const std::optional<std::uint64_t> lost = WholeNumberIn(*read, "lost"))
        LostRecords += *lost;
    else if (const std::optional<std::uint64_t> reached = WholeNumberIn(*read, "reached"))
        Reach(*reached);
    else if (std::string why = TextIn(*read, "cut_short"); !why.empty())
        CutShortBy = std::move(why);
    else
        ++OtherLines;
}

void PlayRecordingReader::ReadHeader(const JsonValue& line)
{
    const JsonValue* seconds = line.IsObject() ? line.Find("tick_seconds") : nullptr;
    if (!line.IsObject() || line.TextOr("type") != kPlayRecordingType)
        Refused = "this is not a recording of play";
    else if (WholeNumberIn(line, "version") != static_cast<std::uint64_t>(kPlayRecordingVersion))
        Refused = std::format("this recording is of a version that cannot be read here; it can read version {}",
                              kPlayRecordingVersion);
    else if (seconds == nullptr || !seconds->IsNumber() || !(seconds->AsNumber() > 0.0))
        Refused = "this recording does not say how long a tick is";
    else
        SecondsPerTick = seconds->AsNumber();
    Begun = Refused.empty();
}

bool PlayRecordingReader::ReadLane(const JsonValue& line)
{
    // Lanes are numbered as they come, so one that is not next is no lane of this recording.
    if (WholeNumberIn(line, "lane") != LanesRead.size() || line.TextOr("kind").empty())
        return false;
    PlayLane lane{ .Kind = TextIn(line, "kind"), .Entity = TextIn(line, "entity"), .Asset = TextIn(line, "asset"),
                   .Label = TextIn(line, "label"), .WithinAt = TextIn(line, "within_at") };
    if (const std::optional<std::uint64_t> within = WholeNumberIn(line, "within"); within && *within < LanesRead.size())
        lane.Within = static_cast<std::uint32_t>(*within);
    LanesRead.push_back(std::move(lane));
    LaneTicks.push_back(0);
    return true;
}

bool PlayRecordingReader::ReadRecord(const JsonValue& line)
{
    const std::optional<std::uint64_t> lane = WholeNumberIn(line, "in");
    const std::optional<std::uint64_t> tick = WholeNumberIn(line, "tick");
    // What a lane did is told in order: whoever plays one back counts on it.
    if (!lane || *lane >= LanesRead.size() || !tick || *tick < LaneTicks[*lane] || line.TextOr("did").empty())
        return false;
    LaneTicks[*lane] = *tick;
    PlayRecord record{ .Tick = *tick, .Lane = static_cast<std::uint32_t>(*lane), .Did = TextIn(line, "did"),
                       .At = TextIn(line, "at"), .Says = TextIn(line, "says") };
    for (const auto& [name, value] : line.AsObject())
        if (name != "in" && name != "tick" && name != "did" && name != "at" && name != "says")
            record.More.emplace_back(name, value);
    RecordsRead.push_back(std::move(record));
    Reach(*tick);
    return true;
}

void PlayRecordingReader::Reach(std::uint64_t tick)
{
    First = HasTick ? std::min(First, tick) : tick;
    Last = HasTick ? std::max(Last, tick) : tick;
    HasTick = true;
}

std::string DescribePlayRecord(const PlayRecord& record)
{
    if (!record.Says.empty())
        return record.Says;
    std::string text;
    for (const auto& [name, value] : record.More)
        text += std::format("{}{} {}", text.empty() ? "" : ", ", name, DescribeValue(value));
    return text.empty() ? record.Did : text;
}
