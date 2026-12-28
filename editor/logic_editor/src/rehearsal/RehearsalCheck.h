#pragma once

#include "rehearsal/KeptRehearsal.h"

#include <cstddef>
#include <filesystem>
#include <functional>
#include <iosfwd>
#include <optional>
#include <string>
#include <vector>

class World;
struct RuntimeAssets;

// Runs `kept` again and answers what is no longer as it was kept; empty when all of it is. `vocabulary` as
// PreviewWorld takes it.
[[nodiscard]] std::string CheckRehearsal(const KeptRehearsal& kept, RuntimeAssets& assets,
                                         const std::function<void(World&)>& vocabulary);

// Where the project in `directory` keeps its rehearsals.
[[nodiscard]] std::filesystem::path RehearsalFolder(const std::filesystem::path& directory);
// The rehearsals kept in `folder`, by name.
[[nodiscard]] std::vector<std::filesystem::path> KeptRehearsalsIn(const std::filesystem::path& folder);
// None, with why, for a file that holds none.
[[nodiscard]] std::optional<KeptRehearsal> LoadKeptRehearsal(const std::filesystem::path& file,
                                                             const RuntimeAssets& assets, std::string& error);
// CheckRehearsal of a file; also answers why it cannot be read.
[[nodiscard]] std::string CheckKeptRehearsal(const std::filesystem::path& file, RuntimeAssets& assets,
                                             const std::function<void(World&)>& vocabulary);

struct RehearsalTally
{
    std::size_t Checked = 0;
    std::size_t Failed = 0;
};
// CheckKeptRehearsal of each in `folder`, with a line on `out` for how it went.
RehearsalTally CheckRehearsalsIn(const std::filesystem::path& folder, RuntimeAssets& assets,
                                 const std::function<void(World&)>& vocabulary, std::ostream& out);
