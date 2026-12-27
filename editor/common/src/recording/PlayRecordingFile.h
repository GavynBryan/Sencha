#pragma once

#include <recording/PlayRecordingReader.h>

#include <cstdint>
#include <filesystem>
#include <string>

// A recording of play, read as far as the game has written it.
class PlayRecordingFile
{
public:
    // Reads its beginning. False, with the reason, for a file that is no recording; nothing is open then.
    [[nodiscard]] bool Open(const std::filesystem::path& file, std::string& error);
    void Close();
    [[nodiscard]] bool IsOpen() const { return !Path.empty(); }

    enum class Added : std::uint8_t
    {
        Nothing,
        More,
        // Another recording was written in its place, and is read from its beginning.
        Another,
    };
    // Reads on from there, some megabytes at most.
    Added ReadOn();

    [[nodiscard]] const std::filesystem::path& File() const { return Path; }
    [[nodiscard]] const PlayRecordingReader& Recording() const { return Reader; }

private:
    std::filesystem::path Path;
    std::uint64_t Taken = 0;
    // The last of what was taken, by which another in its place is known.
    std::string Last;
    PlayRecordingReader Reader;
};
