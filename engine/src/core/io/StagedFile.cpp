#include <core/io/StagedFile.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <string>
#include <system_error>
#include <utility>

#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#include <process.h>
#include <sys/stat.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace
{
#if defined(_WIN32)
    int CreateNew(const std::filesystem::path& path)
    {
        return _wopen(path.c_str(), _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY, _S_IREAD | _S_IWRITE);
    }
    // How many bytes were written, none on a fault.
    std::size_t WriteSome(int file, std::span<const std::byte> bytes)
    {
        const int written = _write(file, bytes.data(), static_cast<unsigned>(std::min<std::size_t>(bytes.size(), 0x40000000u)));
        return written > 0 ? static_cast<std::size_t>(written) : 0;
    }
    bool SyncToDisk(int file) { return _commit(file) == 0; }
    bool Close(int file) { return _close(file) == 0; }
    void SyncDirectoryOf(const std::filesystem::path&) {}
    std::uint64_t ProcessNumber() { return static_cast<std::uint64_t>(_getpid()); }
#else
    int CreateNew(const std::filesystem::path& path)
    {
        return ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
    }
    // How many bytes were written, none on a fault.
    std::size_t WriteSome(int file, std::span<const std::byte> bytes)
    {
        ssize_t written = 0;
        do
            written = ::write(file, bytes.data(), bytes.size());
        while (written < 0 && errno == EINTR);
        return written > 0 ? static_cast<std::size_t>(written) : 0;
    }
    bool SyncToDisk(int file) { return ::fsync(file) == 0; }
    bool Close(int file) { return ::close(file) == 0; }
    void SyncDirectoryOf(const std::filesystem::path& path)
    {
        const std::filesystem::path directory = path.has_parent_path() ? path.parent_path() : ".";
        const int handle = ::open(directory.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (handle < 0)
            return;
        (void)::fsync(handle);
        (void)::close(handle);
    }
    std::uint64_t ProcessNumber() { return static_cast<std::uint64_t>(::getpid()); }
#endif

    std::filesystem::path UniqueStagingPathFor(const std::filesystem::path& path)
    {
        static std::atomic<std::uint64_t> next{ 0 };
        std::filesystem::path staged = path;
        staged += "." + std::to_string(ProcessNumber()) + "-" + std::to_string(next.fetch_add(1)) + ".tmp";
        return staged;
    }
}

std::optional<StagedFile> StagedFile::Beside(std::filesystem::path target)
{
    while (true)
    {
        std::filesystem::path staged = UniqueStagingPathFor(target);
        if (const int file = CreateNew(staged); file != kClosed)
            return StagedFile(std::move(target), std::move(staged), file);
        // A name can be taken: by what a process that crashed under this one's number left.
        if (errno != EEXIST)
            return std::nullopt;
    }
}

StagedFile::StagedFile(std::filesystem::path target, std::filesystem::path staged, int file)
    : Target(std::move(target))
    , Staged(std::move(staged))
    , File(file)
{
}

StagedFile::StagedFile(StagedFile&& other) noexcept
    : Target(std::move(other.Target))
    , Staged(std::exchange(other.Staged, {}))
    , File(std::exchange(other.File, kClosed))
{
}

StagedFile::~StagedFile()
{
    if (File != kClosed)
        (void)Close(File);
    std::error_code ec;
    if (!Staged.empty())
        std::filesystem::remove(Staged, ec);
}

bool StagedFile::Append(std::span<const std::byte> bytes)
{
    while (File != kClosed && !bytes.empty())
    {
        const std::size_t written = WriteSome(File, bytes);
        if (written == 0)
            (void)Close(std::exchange(File, kClosed));
        bytes = bytes.subspan(written);
    }
    return File != kClosed;
}

bool StagedFile::Publish()
{
    if (File == kClosed)
        return false;
    const bool synced = SyncToDisk(File);
    if (!Close(std::exchange(File, kClosed)) || !synced)
        return false;
    std::error_code ec;
    std::filesystem::rename(Staged, Target, ec);
    if (ec)
        return false;
    Staged.clear();
    SyncDirectoryOf(Target);
    return true;
}
