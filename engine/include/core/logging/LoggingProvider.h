#pragma once

#include <core/hash/TransparentStringHash.h>
#include <core/logging/ILogSink.h>
#include <core/logging/LogCategory.h>
#include <core/logging/Logger.h>

#include <atomic>
#include <concepts>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

// Owns the loggers, the sinks and the one lock between them: docs/architecture/logging.md.
// Foundation, passed by reference rather than registered as a service.
class LoggingProvider
{
public:
	LoggingProvider();
	~LoggingProvider();

	LoggingProvider(const LoggingProvider&) = delete;
	LoggingProvider& operator=(const LoggingProvider&) = delete;

	// Every logger reaches the sink from here on, those already handed out included.
	void AddSink(std::unique_ptr<ILogSink> sink);

	template <std::derived_from<ILogSink> TSink, typename... Args>
	TSink& AddSink(Args&&... args)
	{
		auto sink = std::make_unique<TSink>(std::forward<Args>(args)...);
		TSink& added = *sink;
		AddSink(std::unique_ptr<ILogSink>(std::move(sink)));
		return added;
	}

	// Loggers stay valid and go quiet.
	void RemoveSinks();

	void SetMinLevel(LogLevel level);
	[[nodiscard]] LogLevel GetMinLevel() const;

	// One logger per category, valid for the provider's life. A lookup takes the
	// lock: keep the reference where it would run every frame.
	[[nodiscard]] Logger& GetLogger(std::string_view category);

	template <typename T>
	[[nodiscard]] Logger& GetLogger()
	{
		return GetLogger(LogCategoryOf<T>());
	}

private:
	friend class Logger;

	[[nodiscard]] bool IsEnabled(LogLevel level) const
	{
		return static_cast<int>(level) >= Threshold.load(std::memory_order_relaxed);
	}

	void Dispatch(LogLevel level, std::string_view category, std::string_view message);
	void RefreshThreshold();

	mutable std::mutex Mutex;
	std::vector<std::unique_ptr<ILogSink>> Sinks;
	std::unordered_map<std::string, std::unique_ptr<Logger>, TransparentStringHash, std::equal_to<>> Loggers;
	std::uint64_t NextSequence = 1;
	LogLevel MinLevel = LogLevel::Debug;

	// The lowest level anything hears; above every level while there is no sink.
	std::atomic<int> Threshold;
};
