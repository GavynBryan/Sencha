#pragma once

#include <core/io/FileSeries.h>
#include <recording/PlayRecordingWriter.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>

class ConsoleRegistry;
class FixedSimulationLoop;
class Logger;
class World;
struct EndFrameContext;

// Writes what a World's PlayRecordingSources did to a file as play goes on: docs/gameplay/play-recordings.md.
class PlayRecorder
{
public:
    struct Services
    {
        World& Entities;
        const FixedSimulationLoop& Clock;
        // Where a recording goes when nobody names a file; without a folder there is no such place.
        FileSeries Files;
    };

    PlayRecorder(Services services, Logger& log);

    // recording.max_mb. The commands are RegisterPlayRecordingCommands.
    void RegisterLimit(ConsoleRegistry& console);

    // Without a file, the next of its series. Ends the one being made, if any.
    [[nodiscard]] bool Start(std::optional<std::filesystem::path> file, std::string& error);
    void Stop();
    // One recording of what every history holds now, whether or not one is being made.
    [[nodiscard]] bool Save(const std::filesystem::path& file, std::string& error);

    // The file being written; empty when there is none.
    [[nodiscard]] const std::filesystem::path& File() const { return Path; }

    void EndFrame(EndFrameContext&) { WriteOn(); }
    // What happened since it last wrote, while a recording is being made.
    void WriteOn();
    // Ends the recording while what the histories tell of is still there.
    void Close();

private:
    // False once the recording has ended.
    [[nodiscard]] bool IsWritingTo(const std::filesystem::path& file) const;
    [[nodiscard]] bool Append(const std::string& lines);
    void EndFile();

    Services Host;
    Logger& Log;
    std::optional<PlayRecordingWriter> Writer;
    std::ofstream Stream;
    std::filesystem::path Path;
    std::uint64_t Bytes = 0;
    // The tick at which the file next says how far time has come.
    std::uint64_t NextReach = 0;
    unsigned Part = 0;
    // A recording that grows past it stops, and says so in the file and the log.
    std::uint32_t MostMegabytes = 64;
};
