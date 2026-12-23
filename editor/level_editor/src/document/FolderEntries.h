#pragma once

#include <filesystem>
#include <system_error>
#include <vector>

// Listed before anything is done with them, so a caller may delete as it goes. Ends at the first folder that cannot be
// read: something not listed may still be there.
template <typename Iterator>
[[nodiscard]] std::vector<std::filesystem::path> ListFolderBy(const std::filesystem::path& folder)
{
    std::vector<std::filesystem::path> entries;
    std::error_code ec;
    for (Iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
        entries.push_back(it->path());
    return entries;
}

[[nodiscard]] inline std::vector<std::filesystem::path> EntriesOf(const std::filesystem::path& folder)
{
    return ListFolderBy<std::filesystem::directory_iterator>(folder);
}

// And those of every folder in it.
[[nodiscard]] inline std::vector<std::filesystem::path> EntriesUnder(const std::filesystem::path& folder)
{
    return ListFolderBy<std::filesystem::recursive_directory_iterator>(folder);
}
