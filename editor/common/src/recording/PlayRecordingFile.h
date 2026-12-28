#pragma once

#include "recording/PlayRecordingFeed.h"

#include <recording/PlayRecordingReader.h>

#include <cstdint>
#include <filesystem>
#include <string>

// A recording of play, read as far as the game has written it.
class PlayRecordingFile final : public PlayRecordingFeed
{
public:
    // Reads its beginning. False, with the reason, for a file that is no recording; nothing is open then.
    [[nodiscard]] bool Open(const std::filesystem::path& file, std::string& error);
    void Close();
    [[nodiscard]] bool IsOpen() const { return !Path.empty(); }

    // Reads on from there, some megabytes at most.
    Added ReadOn() override;

    [[nodiscard]] const std::filesystem::path& File() const { return Path; }
    [[nodiscard]] const PlayRecordingReader& Recording() const override { return Reader; }

private:
    std::filesystem::path Path;
    std::uint64_t Taken = 0;
    // The last of what was taken, by which another in its place is known.
    std::string Last;
    PlayRecordingReader Reader;
};
