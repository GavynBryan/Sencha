#include <core/io/FileBytes.h>

#include <core/io/ByteRange.h>
#include <core/io/StagedFile.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <system_error>

bool ReadFileBytes(const std::filesystem::path& path, std::vector<std::byte>& out)
{
    const std::shared_ptr<const IByteRange> file = OpenFileRange(path);
    if (file == nullptr)
        return false;
    out.resize(static_cast<std::size_t>(file->Size()));
    return file->ReadAt(0, out);
}

bool ReadFilePrefix(const std::filesystem::path& path,
                    const std::function<std::size_t(std::span<const std::byte>)>& wanted,
                    std::vector<std::byte>& out)
{
    const std::shared_ptr<const IByteRange> file = OpenFileRange(path);
    if (file == nullptr)
        return false;
    const auto size = static_cast<std::size_t>(file->Size());
    out.clear();
    for (std::size_t want = std::min(wanted(out), size); want > out.size(); want = std::min(wanted(out), size))
    {
        const std::size_t have = out.size();
        out.resize(want);
        if (!file->ReadAt(have, std::span(out).subspan(have)))
            return false;
    }
    return true;
}

bool WriteFileBytes(const std::filesystem::path& path, std::span<const std::byte> bytes)
{
    std::optional<StagedFile> staged = StagedFile::Beside(path);
    return staged && staged->Append(bytes) && staged->Publish();
}

bool WriteFileText(const std::filesystem::path& path, std::string_view text)
{
    return WriteFileBytes(path, std::as_bytes(std::span(text.data(), text.size())));
}

bool WriteFileTextMakingFolders(const std::filesystem::path& path, std::string_view text)
{
    std::error_code ec;
    if (path.has_parent_path())
        std::filesystem::create_directories(path.parent_path(), ec);
    return !ec && WriteFileText(path, text);
}
