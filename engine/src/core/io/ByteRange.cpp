#include <core/io/ByteRange.h>

#include <algorithm>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace
{
#if defined(_WIN32)
    using FileHandle = HANDLE;

    FileHandle OpenToRead(const std::filesystem::path& file)
    {
        return ::CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                             OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED, nullptr);
    }
    bool IsOpen(FileHandle file) { return file != INVALID_HANDLE_VALUE; }
    void Close(FileHandle file) { ::CloseHandle(file); }

    bool MeasureFile(FileHandle file, std::uint64_t& size)
    {
        LARGE_INTEGER measured{};
        if (::GetFileSizeEx(file, &measured) == 0)
            return false;
        size = static_cast<std::uint64_t>(measured.QuadPart);
        return true;
    }

    // How many bytes were read, none at the end or on a fault. Each read waits on an event
    // of its own: the handle's is shared by every thread that reads.
    std::size_t ReadSomeAt(FileHandle file, std::uint64_t offset, std::span<std::byte> out)
    {
        OVERLAPPED from{};
        from.Offset = static_cast<DWORD>(offset);
        from.OffsetHigh = static_cast<DWORD>(offset >> 32);
        from.hEvent = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (from.hEvent == nullptr)
            return 0;
        DWORD read = 0;
        const auto wanted = static_cast<DWORD>(std::min<std::size_t>(out.size(), 0x40000000u));
        const bool begun = ::ReadFile(file, out.data(), wanted, nullptr, &from) != 0 || ::GetLastError() == ERROR_IO_PENDING;
        const bool done = begun && ::GetOverlappedResult(file, &from, &read, TRUE) != 0;
        ::CloseHandle(from.hEvent);
        return done ? read : 0;
    }
#else
    using FileHandle = int;

    FileHandle OpenToRead(const std::filesystem::path& file) { return ::open(file.c_str(), O_RDONLY | O_CLOEXEC); }
    bool IsOpen(FileHandle file) { return file >= 0; }
    void Close(FileHandle file) { (void)::close(file); }

    bool MeasureFile(FileHandle file, std::uint64_t& size)
    {
        struct stat about{};
        if (::fstat(file, &about) != 0 || !S_ISREG(about.st_mode))
            return false;
        size = static_cast<std::uint64_t>(about.st_size);
        return true;
    }

    // How many bytes were read, none at the end or on a fault.
    std::size_t ReadSomeAt(FileHandle file, std::uint64_t offset, std::span<std::byte> out)
    {
        ssize_t read = 0;
        do
            read = ::pread(file, out.data(), out.size(), static_cast<off_t>(offset));
        while (read < 0 && errno == EINTR);
        return read > 0 ? static_cast<std::size_t>(read) : 0;
    }
#endif

    class FileRange final : public IByteRange
    {
    public:
        FileRange(FileHandle file, std::uint64_t size)
            : File(file)
            , Bytes(size)
        {
        }
        FileRange(const FileRange&) = delete;
        FileRange& operator=(const FileRange&) = delete;
        ~FileRange() override { Close(File); }

        [[nodiscard]] std::uint64_t Size() const override { return Bytes; }

        [[nodiscard]] bool ReadAt(std::uint64_t offset, std::span<std::byte> out) const override
        {
            while (!out.empty())
            {
                const std::size_t read = ReadSomeAt(File, offset, out);
                if (read == 0)
                    return false;
                offset += read;
                out = out.subspan(read);
            }
            return true;
        }

    private:
        FileHandle File;
        std::uint64_t Bytes;
    };
}

std::shared_ptr<const IByteRange> OpenFileRange(const std::filesystem::path& file)
{
    const FileHandle handle = OpenToRead(file);
    if (!IsOpen(handle))
        return nullptr;
    std::uint64_t size = 0;
    if (MeasureFile(handle, size))
        return std::make_shared<FileRange>(handle, size);
    Close(handle);
    return nullptr;
}
