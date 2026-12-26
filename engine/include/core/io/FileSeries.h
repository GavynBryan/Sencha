#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>

// The files one kind of process leaves in a folder, the newest kept. Each is named
// <Name>-<date>-<time>-<process>-<part><Extension>, so runs side by side never share one.
struct FileSeries
{
	std::filesystem::path Directory = {};
	std::string Name = {};
	// With its dot.
	std::string Extension = {};
	// At least one.
	std::size_t MaxFiles = 10;
};

// The path of this process's next file, its folder made for its owner alone; none, with the reason, when it cannot be.
[[nodiscard]] std::optional<std::filesystem::path> NextFileOf(const FileSeries& series, unsigned part,
                                                              std::string& error);
// Deletes the oldest until, with `newest`, no more than MaxFiles are left.
void DeleteOldestOf(const FileSeries& series, const std::filesystem::path& newest);
