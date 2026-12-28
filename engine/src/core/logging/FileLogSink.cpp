#include <core/logging/FileLogSink.h>

#include <core/logging/LogText.h>

#include <cstdio>
#include <format>
#include <optional>
#include <utility>

namespace fs = std::filesystem;

FileLogSink::FileLogSink(LogFileSeries series)
	: Files{ .Directory = std::move(series.Directory), .Name = std::move(series.Name), .Extension = ".log",
	         .MaxFiles = series.MaxFiles }
	, MaxFileBytes(series.MaxFileBytes)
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
	const bool full = Bytes > 0 && Bytes + line.size() > MaxFileBytes;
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
	std::optional<fs::path> next = NextFileOf(Files, Part + 1, error);
	if (!next)
		return false;
	std::ofstream opened(*next, std::ios::out | std::ios::trunc | std::ios::binary);
	if (!opened)
	{
		error = std::format("could not open '{}'", next->string());
		return false;
	}

	Stream = std::move(opened);
	Path = std::move(*next);
	Bytes = 0;
	++Part;
	DeleteOldestOf(Files, Path);
	return true;
}
