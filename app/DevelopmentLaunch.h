#pragma once

#include <app/LaunchDescriptor.h>

#include <filesystem>
#include <optional>
#include <string>

// What `app` runs: what the descriptor in `file` says, if there is one, with what --game and
// --content-root name in its place. Takes those two out of argv. A file that is there has to be
// right, whatever the flags replace.
[[nodiscard]] std::optional<LaunchDescriptor> DescribeDevelopmentLaunch(const std::filesystem::path& file, int& argc,
                                                                        char** argv, std::string& error);
