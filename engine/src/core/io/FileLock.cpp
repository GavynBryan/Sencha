#include <core/io/FileLock.h>

#include <utility>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace
{
enum class Wanted : std::uint8_t
{
    Shared,
    Exclusive,
};

#if defined(_WIN32)
std::optional<std::intptr_t> Take(const std::filesystem::path& file, Wanted wanted)
{
    const HANDLE handle = ::CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                        nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        return std::nullopt;
    OVERLAPPED from{};
    const DWORD how = wanted == Wanted::Exclusive ? LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY : 0;
    if (::LockFileEx(handle, how, 0, 1, 0, &from) != 0)
        return reinterpret_cast<std::intptr_t>(handle);
    ::CloseHandle(handle);
    return std::nullopt;
}

void Release(std::intptr_t handle)
{
    ::CloseHandle(reinterpret_cast<HANDLE>(handle));
}
#else
std::optional<std::intptr_t> Take(const std::filesystem::path& file, Wanted wanted)
{
    const int handle = ::open(file.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0666);
    if (handle < 0)
        return std::nullopt;
    int taken = 0;
    do
        taken = ::flock(handle, wanted == Wanted::Exclusive ? LOCK_EX | LOCK_NB : LOCK_SH);
    while (taken != 0 && errno == EINTR);
    if (taken == 0)
        return handle;
    ::close(handle);
    return std::nullopt;
}

void Release(std::intptr_t handle)
{
    ::close(static_cast<int>(handle));
}
#endif
} // namespace

std::optional<FileLock> FileLock::Share(const std::filesystem::path& file)
{
    const std::optional<std::intptr_t> handle = Take(file, Wanted::Shared);
    return handle ? std::optional(FileLock(*handle)) : std::nullopt;
}

std::optional<FileLock> FileLock::TryExclusive(const std::filesystem::path& file)
{
    const std::optional<std::intptr_t> handle = Take(file, Wanted::Exclusive);
    return handle ? std::optional(FileLock(*handle)) : std::nullopt;
}

FileLock::FileLock(FileLock&& other) noexcept : Handle(std::exchange(other.Handle, kNone)) {}

FileLock& FileLock::operator=(FileLock&& other) noexcept
{
    std::swap(Handle, other.Handle);
    return *this;
}

FileLock::~FileLock()
{
    if (Handle != kNone)
        Release(Handle);
}
