#include <recording/PlayRecordingWriter.h>

#include <core/json/JsonStringify.h>

#include <algorithm>

namespace
{
void AppendText(JsonValue::Object& line, const char* name, const std::string& text)
{
    if (!text.empty())
        line.emplace_back(name, JsonValue(text));
}

JsonValue NumberValue(std::uint64_t number)
{
    return JsonValue(static_cast<double>(number));
}
} // namespace

PlayRecordingWriter::PlayRecordingWriter(double tickSeconds)
{
    Append({ { "type", JsonValue(std::string(kPlayRecordingType)) },
             { "version", NumberValue(kPlayRecordingVersion) },
             { "tick_seconds", JsonValue(tickSeconds) } });
}

std::uint32_t PlayRecordingWriter::Open(const std::string& key, const PlayLane& lane)
{
    const std::uint32_t number = static_cast<std::uint32_t>(Lanes.size());
    Lanes.emplace(key, number);
    LaneTicks.push_back(0);
    JsonValue::Object line{ { "lane", NumberValue(number) }, { "kind", JsonValue(lane.Kind) } };
    AppendText(line, "entity", lane.Entity);
    AppendText(line, "asset", lane.Asset);
    AppendText(line, "label", lane.Label);
    if (lane.Within)
        line.emplace_back("within", NumberValue(*lane.Within));
    AppendText(line, "within_at", lane.WithinAt);
    Append(std::move(line));
    return number;
}

void PlayRecordingWriter::Add(const PlayRecord& record)
{
    std::uint64_t& tick = LaneTicks[record.Lane];
    tick = std::max(tick, record.Tick);
    Reached = std::max(Reached, tick);
    JsonValue::Object line{ { "in", NumberValue(record.Lane) },
                            { "tick", NumberValue(tick) },
                            { "did", JsonValue(record.Did) } };
    AppendText(line, "at", record.At);
    AppendText(line, "says", record.Says);
    line.insert(line.end(), record.More.begin(), record.More.end());
    Append(std::move(line));
}

void PlayRecordingWriter::AddLost(std::string_view kind, std::uint64_t count)
{
    if (count != 0)
        Append({ { "lost", NumberValue(count) }, { "kind", JsonValue(std::string(kind)) } });
}

void PlayRecordingWriter::Reach(std::uint64_t tick)
{
    if (tick <= Reached)
        return;
    Reached = tick;
    Append({ { "reached", NumberValue(tick) } });
}

void PlayRecordingWriter::CutShort(std::string_view why)
{
    Append({ { "cut_short", JsonValue(std::string(why)) } });
}

void PlayRecordingWriter::Append(JsonValue::Object line)
{
    Lines += JsonStringify(JsonValue(std::move(line)));
    Lines += '\n';
}
