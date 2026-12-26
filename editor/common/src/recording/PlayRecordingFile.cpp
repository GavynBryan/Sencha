#include "recording/PlayRecordingFile.h"

#include <algorithm>
#include <format>
#include <fstream>
#include <system_error>

namespace
{
// So that a long recording opens over several frames rather than stopping one.
constexpr std::uint64_t kMostAtOnce = 4 * 1024 * 1024;
constexpr std::size_t kKnownBy = 256;

std::string BytesAt(std::ifstream& stream, std::uint64_t at, std::uint64_t count)
{
    std::string bytes(static_cast<std::size_t>(count), '\0');
    stream.clear();
    stream.seekg(static_cast<std::streamoff>(at));
    stream.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    bytes.resize(static_cast<std::size_t>(std::max<std::streamsize>(stream.gcount(), 0)));
    return bytes;
}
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
    if (error.empty() && !Reader.HasBegun())
        error = std::format("'{}' has no recording in it", file.string());
    if (!error.empty())
        Close();
    return error.empty();
}

void PlayRecordingFile::Close()
{
    *this = {};
}

PlayRecordingFile::Added PlayRecordingFile::ReadOn()
{
    std::error_code unreadable;
    const std::uint64_t size = IsOpen() ? std::filesystem::file_size(Path, unreadable) : 0;
    if (unreadable || size == Taken)
        return Added::Nothing;
    std::ifstream stream(Path, std::ios::binary);
    if (!stream)
        return Added::Nothing;
    const bool isAnother = size < Taken || BytesAt(stream, Taken - Last.size(), Last.size()) != Last;
    if (isAnother)
    {
        Reader = {};
        Taken = 0;
    }
    const std::string added = BytesAt(stream, Taken, std::min(size - Taken, kMostAtOnce));
    Taken += added.size();
    Last = added.substr(added.size() - std::min(added.size(), kKnownBy));
    Reader.Read(added);
    return isAnother ? Added::Another : added.empty() ? Added::Nothing : Added::More;
}
