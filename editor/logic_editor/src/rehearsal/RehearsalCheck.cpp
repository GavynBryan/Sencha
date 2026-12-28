#include "rehearsal/RehearsalCheck.h"

#include "rehearsal/LogicRehearsal.h"

#include <assets/runtime/RuntimeAssets.h>
#include <core/io/FileBytes.h>
#include <core/io/FilesByAge.h>

#include <algorithm>
#include <cstddef>
#include <ostream>

std::string CheckRehearsal(const KeptRehearsal& kept, RuntimeAssets& assets, const std::function<void(World&)>& vocabulary)
{
    const LogicRehearsal rehearsal(assets, vocabulary, kept.Script);
    const PlayRecordingReader& did = rehearsal.Stage().Recording();
    if (const std::string& problem = rehearsal.Stage().Problem(); !problem.empty())
        return problem;
    if (std::string problem = WhyNotWhole(did); !problem.empty())
        return problem;
    return FirstDifference(kept.Expects, RehearsedDeedsIn(did), did.TickSeconds());
}

std::filesystem::path RehearsalFolder(const std::filesystem::path& directory)
{
    return directory / ".rehearsals";
}

std::vector<std::filesystem::path> KeptRehearsalsIn(const std::filesystem::path& folder)
{
    std::vector<std::filesystem::path> files = FilesNewestFirst(
        folder, [](const std::filesystem::path& file) { return file.extension() == kKeptRehearsalExtension; });
    std::ranges::sort(files);
    return files;
}

std::optional<KeptRehearsal> LoadKeptRehearsal(const std::filesystem::path& file, const RuntimeAssets& assets,
                                               std::string& error)
{
    std::vector<std::byte> bytes;
    if (!ReadFileBytes(file, bytes))
    {
        error = "The file cannot be read.";
        return std::nullopt;
    }
    return ParseKeptRehearsal(BytesAsText(bytes), assets.Registry, error);
}

std::string CheckKeptRehearsal(const std::filesystem::path& file, RuntimeAssets& assets,
                               const std::function<void(World&)>& vocabulary)
{
    std::string error;
    const std::optional<KeptRehearsal> kept = LoadKeptRehearsal(file, assets, error);
    return kept ? CheckRehearsal(*kept, assets, vocabulary) : error;
}

RehearsalTally CheckRehearsalsIn(const std::filesystem::path& folder, RuntimeAssets& assets,
                                 const std::function<void(World&)>& vocabulary, std::ostream& out)
{
    RehearsalTally tally;
    for (const std::filesystem::path& file : KeptRehearsalsIn(folder))
    {
        const std::string wrong = CheckKeptRehearsal(file, assets, vocabulary);
        out << (wrong.empty() ? "ok " : "failed ") << file.stem().string() << (wrong.empty() ? "" : ": ") << wrong << '\n';
        ++tally.Checked;
        tally.Failed += wrong.empty() ? 0 : 1;
    }
    return tally;
}
