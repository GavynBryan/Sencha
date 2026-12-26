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

bool PackageFileOutput::Publish(std::string& error)
{
    for (std::size_t volume = Volumes.size(); volume-- > 0;)
        if (!Volumes[volume].Publish())
        {
            error = std::format("could not write '{}'",
                                PackageVolumeFile(First, static_cast<std::uint32_t>(volume)).generic_string());
            return false;
        }
    std::error_code ec;
    auto left = static_cast<std::uint32_t>(Volumes.size());
    while (std::filesystem::remove(PackageVolumeFile(First, left), ec))
        ++left;
    if (ec)
        error = std::format("could not remove a volume '{}' no longer has: {}", First.generic_string(), ec.message());
    return !ec;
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
    // Windows replaces no file that is open.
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
    Staged = StagedFile::Beside(File);
    std::vector<std::byte> copied;
    for (std::uint64_t at = 0; Staged && at < Matched; at += copied.size())
    {
        copied.resize(std::min<std::uint64_t>(Matched - at, 4 * 1024 * 1024));
        if (!Standing->ReadAt(at, copied) || !Staged->Append(copied))
            return false;
    }
    return Staged.has_value();
}
