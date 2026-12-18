#pragma once

#include <core/logging/ILogSink.h>
#include <core/logging/RepeatedFailureLog.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

// The log files one kind of process keeps. Each run opens its own, named
// <Name>-<date>-<time>-<process>-<part>.log, so runs side by side never share one.
struct LogFileSeries
{
	std::filesystem::path Directory;
	std::string Name;
	std::size_t MaxFiles = 10;
	std::uintmax_t MaxFileBytes = 16 * 1024 * 1024;
};

// Writes every line to disk as it is logged, so the last one before a crash is
// there. A full file is followed by a new part, and the oldest files go.
class FileLogSink final : public ILogSink
{
public:
	// Null, with the reason in `error`, when no file could be opened.
	[[nodiscard]] static std::unique_ptr<FileLogSink> Open(LogFileSeries series, std::string& error);

	void Write(const LogRecord& record) override;

	[[nodiscard]] const std::filesystem::path& File() const { return Path; }

private:
	explicit FileLogSink(LogFileSeries series);

	[[nodiscard]] bool OpenNextPart(std::string& error);
	[[nodiscard]] bool Append(const std::string& line, std::string& error);
	void DeleteOldest() const;

	LogFileSeries Series;
	std::filesystem::path Path;
	std::ofstream Stream;
	std::uintmax_t Bytes = 0;
	unsigned Part = 0;
	RepeatedFailureLog LostLines;
};
