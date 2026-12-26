#include <app/PlayRecorder.h>

#include <core/console/ConsoleRegistry.h>
#include <core/console/LimitCVars.h>
#include <core/io/FileBytes.h>
#include <core/logging/Logger.h>
#include <ecs/World.h>
#include <recording/PlayRecordingSources.h>
#include <time/SimClock.h>

#include <cmath>
#include <format>
#include <utility>

namespace
{
constexpr std::uint64_t kBytesPerMegabyte = 1024 * 1024;

void WriteHistories(World& world, PlayRecordingWriter& writer)
{
    for (const PlayRecordingSource& source : PlayRecordingSourcesOf(world).All())
        source.Write(world, writer);
}
} // namespace

PlayRecorder::PlayRecorder(Services services, Logger& log)
    : Host(std::move(services))
    , Log(log)
{
    Host.Files.Extension = kPlayRecordingExtension;
}

void PlayRecorder::RegisterConsole(ConsoleRegistry& console)
{
    RegisterLiveLimit(console, "recording.max_mb", MostMegabytes, 4096.0,
                      "How large one recording of play may grow, in megabytes. One that would grow past it stops there, "
                      "and says so in its file and in the log.",
                      1.0);
    (void)console.RegisterCommand({
        .Name = "recording.start",
        .Owner = "engine",
        .Usage = "recording.start [file]",
        .Help = "Records what graphs, abilities and traced rigs do from here on, for Kairo to play back. It begins with "
                "what their histories still hold.",
        .RequiredPhase = ConsolePhase::SystemsRegistered,
        .Callback = [this](ConsoleExecutionContext&, std::span<const std::string> args) {
            std::string error;
            if (args.size() > 1)
                return ConsoleResult::Failed("usage: recording.start [file]");
            if (!Start(args.empty() ? std::nullopt : std::optional<std::filesystem::path>(args[0]), error))
                return ConsoleResult::Failed(error);
            ConsoleResult result;
            result.Info(std::format("recording to {}", Path.string()));
            return result;
        },
    });
    (void)console.RegisterCommand({
        .Name = "recording.stop",
        .Owner = "engine",
        .Usage = "recording.stop",
        .Help = "Ends the recording being made.",
        .RequiredPhase = ConsolePhase::SystemsRegistered,
        .Callback = [this](ConsoleExecutionContext&, std::span<const std::string>) {
            if (!Writer)
                return ConsoleResult::Failed("nothing is being recorded");
            ConsoleResult result;
            result.Info(std::format("recorded {}", Path.string()));
            Stop();
            return result;
        },
    });
    (void)console.RegisterCommand({
        .Name = "recording.save",
        .Owner = "engine",
        .Usage = "recording.save <file>",
        .Help = "Writes what the histories of graphs, abilities and traced rigs still hold as a recording, for when "
                "something has just gone wrong and nothing was recording.",
        .RequiredPhase = ConsolePhase::SystemsRegistered,
        .Callback = [this](ConsoleExecutionContext&, std::span<const std::string> args) {
            std::string error;
            if (args.size() != 1)
                return ConsoleResult::Failed("usage: recording.save <file>");
            if (!Save(args[0], error))
                return ConsoleResult::Failed(error);
            ConsoleResult result;
            result.Info(std::format("wrote {}", args[0]));
            return result;
        },
    });
}

bool PlayRecorder::Start(std::optional<std::filesystem::path> file, std::string& error)
{
    Stop();
    const bool named = file.has_value();
    if (!named && Host.Files.Directory.empty())
    {
        error = "there is no folder for recordings here; name a file";
        return false;
    }
    if (!named && !(file = NextFileOf(Host.Files, ++Part, error)))
        return false;
    Stream.open(*file, std::ios::out | std::ios::trunc | std::ios::binary);
    if (!Stream)
    {
        error = std::format("could not open '{}'", file->string());
        Close();
        return false;
    }
    if (!named)
        DeleteOldestOf(Host.Files, *file);
    Path = std::move(*file);
    Writer.emplace(Host.Clock.GetFixedDt());
    WriteOn();
    if (!Writer)
        error = "the recording ended as it began; the log says why";
    return Writer.has_value();
}

void PlayRecorder::Stop()
{
    WriteOn();
    Close();
}

bool PlayRecorder::Save(const std::filesystem::path& file, std::string& error)
{
    PlayRecordingWriter writer(Host.Clock.GetFixedDt());
    WriteHistories(Host.Entities, writer);
    writer.Reach(Host.Clock.GetTickIndex());
    if (WriteFileText(file, writer.Take()))
        return true;
    error = std::format("could not write '{}'", file.string());
    return false;
}

void PlayRecorder::Shutdown()
{
    Stop();
}

void PlayRecorder::WriteOn()
{
    if (!Writer)
        return;
    const std::uint64_t tick = Host.Clock.GetTickIndex();
    WriteHistories(Host.Entities, *Writer);
    std::string lines = Writer->Take();
    if (lines.empty() && tick < NextReach)
        return;
    Writer->Reach(tick);
    lines += Writer->Take();
    NextReach = tick + static_cast<std::uint64_t>(std::ceil(1.0 / Host.Clock.GetFixedDt()));
    if (!Append(lines))
        Close();
}

bool PlayRecorder::Append(const std::string& lines)
{
    const bool fits = Bytes + lines.size() <= MostMegabytes * kBytesPerMegabyte;
    if (!fits)
    {
        Writer->CutShort(std::format("it had grown to {} MB (recording.max_mb)", MostMegabytes));
        Log.Warn("the recording '{}' stopped: it had grown to {} MB (recording.max_mb)", Path.string(), MostMegabytes);
    }
    Stream << (fits ? lines : Writer->Take()) << std::flush;
    Bytes += lines.size();
    if (!Stream)
        Log.Error("the recording '{}' stopped: it could not be written to", Path.string());
    return fits && Stream;
}

void PlayRecorder::Close()
{
    Writer.reset();
    Stream = {};
    Path.clear();
    Bytes = 0;
}
