#include <core/io/FileSeries.h>

#include <core/io/FilesByAge.h>
#include <core/text/LocalTimeText.h>

#include <algorithm>
#include <chrono>
#include <format>
#include <string_view>
#include <system_error>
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

	bool IsStamp(std::string_view text)
	{
		return text.find('-') == 8 && std::ranges::count(text, '-') == 3
			&& text.find_first_not_of("0123456789-") == std::string_view::npos;
	}

	// Only a stamp may follow the name: "arena" leaves "arena-server-..." and "arena-2-..." alone.
	bool BelongsTo(const FileSeries& series, const fs::path& file)
	{
		const std::string stem = file.stem().string();
		const std::string prefix = series.Name + "-";
		return file.extension() == series.Extension && stem.starts_with(prefix)
			&& IsStamp(std::string_view(stem).substr(prefix.size()));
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
	const std::vector<fs::path> others = FilesNewestFirst(
		series.Directory, [&](const fs::path& file) { return file != newest && BelongsTo(series, file); });
	std::error_code ignored;
	for (std::size_t i = series.MaxFiles - 1; i < others.size(); ++i)
		fs::remove(others[i], ignored);
}
