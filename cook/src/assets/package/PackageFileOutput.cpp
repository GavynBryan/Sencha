#include <assets/package/PackageFileOutput.h>

#include <assets/package/PackageFormat.h>

#include <algorithm>
#include <format>
#include <system_error>
#include <utility>

PackageFileOutput::PackageFileOutput(std::filesystem::path first)
    : First(std::move(first))
{
}

bool PackageFileOutput::Append(std::uint32_t volume, std::span<const std::byte> bytes)
{
    if (volume == Volumes.size())
        Volumes.emplace_back(PackageVolumeFile(First, volume));
    return Volumes.at(volume).Append(bytes);
}

bool PackageFileOutput::Finish(std::string& error)
{
    for (std::size_t volume = Volumes.size(); volume-- > 0;)
        if (!Volumes[volume].Publish())
        {
            error = std::format("could not write '{}'",
                                PackageVolumeFile(First, static_cast<std::uint32_t>(volume)).generic_string());
            return false;
        }
    return RemoveVolumesPast(static_cast<std::uint32_t>(Volumes.size()), error);
}

bool PackageFileOutput::RemoveVolumesPast(std::uint32_t count, std::string& error) const
{
    std::error_code ec;
    std::uint32_t end = count;
    while (std::filesystem::exists(PackageVolumeFile(First, end), ec))
        ++end;
    // The last one first: stopped part way, the rest are still found by counting up.
    while (end-- > count)
        if (const std::filesystem::path old = PackageVolumeFile(First, end); !std::filesystem::remove(old, ec))
        {
            error = std::format("the package is written, but '{}' of the one before it could not be removed: {}",
                                old.generic_string(), ec.message());
            return false;
        }
    return true;
}

PackageFileOutput::Volume::Volume(std::filesystem::path file)
    : File(std::move(file))
    , Standing(OpenFileRange(File))
{
}

bool PackageFileOutput::Volume::Append(std::span<const std::byte> bytes)
{
    if (!Staged && StandsNext(bytes))
    {
        Matched += bytes.size();
        return true;
    }
    return (Staged || StageWhatMatched()) && Staged->Append(bytes);
}

bool PackageFileOutput::Volume::Publish()
{
    if (!Staged && Standing != nullptr && Matched == Standing->Size())
        return true;
    if (!Staged && !StageWhatMatched())
        return false;
    // Windows may refuse to replace a file that is open.
    Standing.reset();
    return Staged->Publish();
}

bool PackageFileOutput::Volume::StandsNext(std::span<const std::byte> bytes) const
{
    if (Standing == nullptr || bytes.size() > Standing->Size() - Matched)
        return false;
    std::vector<std::byte> standing(bytes.size());
    return Standing->ReadAt(Matched, standing) && std::ranges::equal(standing, bytes);
}

bool PackageFileOutput::Volume::StageWhatMatched()
{
    std::error_code ec;
    if (File.has_parent_path())
        std::filesystem::create_directories(File.parent_path(), ec);
    std::optional<StagedFile> staged = StagedFile::Beside(File);
    std::vector<std::byte> copied;
    for (std::uint64_t at = 0; staged && at < Matched; at += copied.size())
    {
        copied.resize(std::min<std::uint64_t>(Matched - at, 4 * 1024 * 1024));
        if (!Standing->ReadAt(at, copied) || !staged->Append(copied))
            return false;
    }
    if (staged)
        Staged.emplace(std::move(*staged));
    return staged.has_value();
}
