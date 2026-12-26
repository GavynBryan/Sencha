#include <app/PlayRecorder.h>

#include <core/console/LimitCVars.h>
#include <core/io/FileBytes.h>
#include <core/logging/Logger.h>
#include <ecs/World.h>
#include <recording/PlayRecordingSources.h>
#include <time/SimClock.h>

#include <cmath>
#include <format>
#include <system_error>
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

void PlayRecorder::RegisterLimit(ConsoleRegistry& console)
{
    RegisterLiveLimit(console, "recording.max_mb", MostMegabytes, 4096.0,
                      "How large one recording of play may grow, in megabytes. One that would grow past it stops there, "
                      "and says so in its file and in the log.",
                      1.0);
}

bool PlayRecorder::Start(std::optional<std::filesystem::path> file, std::string& error)
{
    const bool named = file.has_value();
    if (!named && Host.Files.Directory.empty())
    {
        error = "there is no folder for recordings here; name a file";
        return false;
    }
    if (!named && !(file = NextFileOf(Host.Files, ++Part, error)))
        return false;
    // One that cannot be begun leaves the one being made alone, unless it is to be in its place.
    if (IsWritingTo(*file))
        Stop();
    std::ofstream begun(*file, std::ios::out | std::ios::trunc | std::ios::binary);
    if (!begun)
    {
        error = std::format("could not open '{}'", file->string());
        return false;
    }
    Stop();
    if (!named)
        DeleteOldestOf(Host.Files, *file);
    Stream = std::move(begun);
    Path = std::move(*file);
    Writer.emplace(Host.Clock.GetFixedDt());
    // By itself, so that no limit on what the histories hold leaves a file that does not say what it is.
    if (!Append(Writer->Take()))
        EndFile();
    WriteOn();
    if (!Writer)
        error = "the recording ended as it began; the log says why";
    return Writer.has_value();
}

void PlayRecorder::Stop()
{
    NextReach = 0;
    WriteOn();
    EndFile();
}

bool PlayRecorder::Save(const std::filesystem::path& file, std::string& error)
{
    if (IsWritingTo(file))
    {
        error = std::format("'{}' is being recorded to; name another file", file.string());
        return false;
    }
    PlayRecordingWriter writer(Host.Clock.GetFixedDt());
    WriteHistories(Host.Entities, writer);
    writer.Reach(Host.Clock.GetTickIndex());
    if (WriteFileText(file, writer.Take()))
        return true;
    error = std::format("could not write '{}'", file.string());
    return false;
}

void PlayRecorder::Close()
{
    Stop();
}

void PlayRecorder::WriteOn()
{
    if (!Writer)
        return;
    const std::uint64_t tick = Host.Clock.GetTickIndex();
    WriteHistories(Host.Entities, *Writer);
    if (tick >= NextReach)
    {
        Writer->Reach(tick);
        NextReach = tick + static_cast<std::uint64_t>(std::ceil(1.0 / Host.Clock.GetFixedDt()));
    }
    const std::string lines = Writer->Take();
    if (!lines.empty() && !Append(lines))
        EndFile();
}

bool PlayRecorder::IsWritingTo(const std::filesystem::path& file) const
{
    std::error_code notThere;
    return Writer.has_value() && std::filesystem::equivalent(file, Path, notThere);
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

void PlayRecorder::EndFile()
{
    Writer.reset();
    Stream = {};
    Path.clear();
    Bytes = 0;
    NextReach = 0;
}
