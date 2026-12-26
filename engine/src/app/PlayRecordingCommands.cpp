#include <app/PlayRecordingCommands.h>

#include <app/PlayRecorder.h>
#include <core/console/ConsoleRegistry.h>

#include <filesystem>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <utility>

namespace
{
using Arguments = std::span<const std::string>;

ConsoleResult Said(std::string text)
{
    ConsoleResult result;
    result.Info(std::move(text));
    return result;
}

ConsoleResult StartRecording(PlayRecorder& recorder, Arguments args)
{
    if (args.size() > 1)
        return ConsoleResult::Failed("usage: recording.start [file]");
    std::string error;
    if (!recorder.Start(args.empty() ? std::nullopt : std::optional<std::filesystem::path>(args[0]), error))
        return ConsoleResult::Failed(error);
    return Said(std::format("recording to {}", recorder.File().string()));
}

ConsoleResult StopRecording(PlayRecorder& recorder, Arguments)
{
    const std::string file = recorder.File().string();
    if (file.empty())
        return ConsoleResult::Failed("nothing is being recorded");
    recorder.Stop();
    return Said(std::format("recorded {}", file));
}

ConsoleResult SaveRecording(PlayRecorder& recorder, Arguments args)
{
    if (args.size() != 1)
        return ConsoleResult::Failed("usage: recording.save <file>");
    std::string error;
    if (!recorder.Save(args[0], error))
        return ConsoleResult::Failed(error);
    return Said(std::format("wrote {}", args[0]));
}
} // namespace

void RegisterPlayRecordingCommands(ConsoleRegistry& console, std::function<PlayRecorder*()> recorder)
{
    const auto add = [&](const char* name, const char* usage, const char* help,
                         ConsoleResult (*run)(PlayRecorder&, Arguments)) {
        (void)console.RegisterCommand({
            .Name = name,
            .Owner = "engine",
            .Usage = usage,
            .Help = help,
            .RequiredPhase = ConsolePhase::SystemsRegistered,
            .Callback = [recorder, run](ConsoleExecutionContext&, Arguments args) {
                PlayRecorder* const found = recorder();
                return found != nullptr ? run(*found, args) : ConsoleResult::Failed("nothing can be recorded here");
            },
        });
    };
    add("recording.start", "recording.start [file]",
        "Records what graphs, abilities and traced rigs do from here on. It begins with what their histories still "
        "hold.",
        StartRecording);
    add("recording.stop", "recording.stop", "Ends the recording being made.", StopRecording);
    add("recording.save", "recording.save <file>",
        "Writes what the histories of graphs, abilities and traced rigs still hold as a recording, for when something "
        "has just gone wrong and nothing was recording.",
        SaveRecording);
}
