#include <core/io/FileSeries.h>

#include <core/text/LocalTimeText.h>

#include <algorithm>
#include <chrono>
#include <format>
#include <string_view>
#include <system_error>
#include <tuple>
#include <vector>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace
{
	long ProcessNumber()
	{
#ifdef _WIN32
		return _getpid();
#else
		return static_cast<long>(::getpid());
#endif
	}

	// Only the stamp may follow the name: a "game" series leaves "game-server-..." alone.
	bool BelongsTo(const FileSeries& series, const fs::path& file)
	{
		const std::string stem = file.stem().string();
		const std::string prefix = series.Name + "-";
		return file.extension() == series.Extension && stem.starts_with(prefix)
			&& stem.find_first_not_of("0123456789-", prefix.size()) == std::string::npos;
	}

	bool CreatePrivateDirectory(const fs::path& directory, std::string& error)
	{
		std::error_code failure;
		if (fs::create_directories(directory, failure))
			fs::permissions(directory, fs::perms::owner_all, failure);
		if (failure)
			error = std::format("could not create '{}': {}", directory.string(), failure.message());
		return !failure;
	}
}

std::optional<fs::path> NextFileOf(const FileSeries& series, unsigned part, std::string& error)
{
	if (!CreatePrivateDirectory(series.Directory, error))
		return std::nullopt;
	const std::string stamp = LocalTimeText(std::chrono::system_clock::now(), "%Y%m%d-%H%M%S");
	return series.Directory
		/ std::format("{}-{}-{}-{}{}", series.Name, stamp, ProcessNumber(), part, series.Extension);
}

void DeleteOldestOf(const FileSeries& series, const fs::path& newest)
{
	std::vector<std::tuple<fs::file_time_type, fs::path>> others;
	std::error_code failure;
	for (fs::directory_iterator entry(series.Directory, failure), end; !failure && entry != end; entry.increment(failure))
	{
		std::error_code unreadable;
		if (entry->path() != newest && entry->is_regular_file(unreadable) && BelongsTo(series, entry->path()))
			others.emplace_back(entry->last_write_time(unreadable), entry->path());
	}

	if (others.size() < series.MaxFiles)
		return;
	std::ranges::sort(others);
	others.resize(others.size() + 1 - series.MaxFiles);
	for (const auto& [written, file] : others)
		fs::remove(file, failure);
}
