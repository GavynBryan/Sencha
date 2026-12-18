#include <core/logging/FileLogSink.h>

#include <core/logging/LogText.h>
#include <core/text/LocalTimeText.h>

#include <algorithm>
#include <cstdio>
#include <format>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace
{
	constexpr std::string_view kExtension = ".log";

	long ProcessNumber()
	{
#ifdef _WIN32
		return _getpid();
#else
		return static_cast<long>(::getpid());
#endif
	}

	// Only the stamp may follow the name: a "game" series leaves "game-server-..." alone.
	bool BelongsTo(const LogFileSeries& series, const fs::path& file)
	{
		const std::string stem = file.stem().string();
		const std::string prefix = series.Name + "-";
		return file.extension() == kExtension && stem.starts_with(prefix)
			&& stem.find_first_not_of("0123456789-", prefix.size()) == std::string::npos;
	}

	// Server logs name the addresses players joined from, so the folder is its owner's alone.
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

FileLogSink::FileLogSink(LogFileSeries series)
	: Series(std::move(series))
{
}

std::unique_ptr<FileLogSink> FileLogSink::Open(LogFileSeries series, std::string& error)
{
	std::unique_ptr<FileLogSink> sink(new FileLogSink(std::move(series)));
	if (!sink->OpenNextPart(error))
		return nullptr;
	return sink;
}

void FileLogSink::Write(const LogRecord& record)
{
	std::string error;
	if (!Append(FormatLogLine(record), error))
	{
		// Past the logger, which is what called this.
		if (LostLines.Record())
			std::fprintf(stderr, "Log lines are not reaching the log file: %s\n", error.c_str());
		(void)LostLines.EndPeriod();
		return;
	}
	if (const auto lost = LostLines.EndPeriod())
	{
		const std::string message = std::format("{} line(s) before this one could not be written", lost->Failures);
		(void)Append(FormatLogLine({ .Time = record.Time,
		                             .Level = LogLevel::Warning,
		                             .Category = "FileLogSink",
		                             .Message = message }),
		             error);
	}
}

bool FileLogSink::Append(const std::string& line, std::string& error)
{
	const bool full = Bytes > 0 && Bytes + line.size() > Series.MaxFileBytes;
	if ((full || !Stream.is_open()) && !OpenNextPart(error))
		return false;

	Stream.clear();
	Stream << line << std::flush;
	if (!Stream)
	{
		error = std::format("could not write to '{}'", Path.string());
		return false;
	}
	Bytes += line.size();
	return true;
}

bool FileLogSink::OpenNextPart(std::string& error)
{
	if (!CreatePrivateDirectory(Series.Directory, error))
		return false;

	const std::string stamp = LocalTimeText(std::chrono::system_clock::now(), "%Y%m%d-%H%M%S");
	fs::path next = Series.Directory
		/ std::format("{}-{}-{}-{}{}", Series.Name, stamp, ProcessNumber(), Part + 1, kExtension);
	std::ofstream opened(next, std::ios::out | std::ios::trunc | std::ios::binary);
	if (!opened)
	{
		error = std::format("could not open '{}'", next.string());
		return false;
	}

	Stream = std::move(opened);
	Path = std::move(next);
	Bytes = 0;
	++Part;
	DeleteOldest();
	return true;
}

void FileLogSink::DeleteOldest() const
{
	std::vector<std::tuple<fs::file_time_type, fs::path>> others;
	std::error_code failure;
	for (fs::directory_iterator entry(Series.Directory, failure), end; !failure && entry != end; entry.increment(failure))
	{
		std::error_code unreadable;
		if (entry->path() != Path && entry->is_regular_file(unreadable) && BelongsTo(Series, entry->path()))
			others.emplace_back(entry->last_write_time(unreadable), entry->path());
	}

	if (others.size() < Series.MaxFiles)
		return;
	std::ranges::sort(others);
	others.resize(others.size() + 1 - Series.MaxFiles);
	for (const auto& [written, file] : others)
		fs::remove(file, failure);
}
