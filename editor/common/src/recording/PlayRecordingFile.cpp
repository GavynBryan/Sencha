#include "recording/PlayRecordingFile.h"

#include <algorithm>
#include <format>
#include <fstream>
#include <system_error>

namespace
{
// So that a long recording opens over several frames rather than stopping one.
constexpr std::uint64_t kMostAtOnce = 4 * 1024 * 1024;
} // namespace

bool PlayRecordingFile::Open(const std::filesystem::path& file, std::string& error)
{
    Close();
    std::error_code unreadable;
    if (!std::filesystem::is_regular_file(file, unreadable))
    {
        error = std::format("'{}' cannot be opened", file.string());
        return false;
    }
    Path = file;
    (void)ReadOn();
    error = Reader.Problem();
    if (!error.empty())
        Close();
    return error.empty();
}

void PlayRecordingFile::Close()
{
    *this = {};
}

bool PlayRecordingFile::ReadOn()
{
    std::error_code unreadable;
    const std::uint64_t size = IsOpen() ? std::filesystem::file_size(Path, unreadable) : 0;
    if (unreadable || size == Taken)
        return false;
    // Another recording was begun in its place.
    if (size < Taken)
    {
        Reader = {};
        Taken = 0;
    }
    std::string added(static_cast<std::size_t>(std::min(size - Taken, kMostAtOnce)), '\0');
    std::ifstream stream(Path, std::ios::binary);
    stream.seekg(static_cast<std::streamoff>(Taken));
    stream.read(added.data(), static_cast<std::streamsize>(added.size()));
    added.resize(static_cast<std::size_t>(std::max<std::streamsize>(stream.gcount(), 0)));
    Taken += added.size();
    Reader.Read(added);
    return !added.empty();
}
