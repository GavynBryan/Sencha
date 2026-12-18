#include <core/logging/LoggingProvider.h>

#include <cassert>
#include <limits>

namespace
{
	constexpr int kNothingListens = std::numeric_limits<int>::max();

	thread_local const LoggingProvider* DispatchingHere = nullptr;

	class DispatchScope
	{
	public:
		explicit DispatchScope(const LoggingProvider& provider)
			: Previous(std::exchange(DispatchingHere, &provider))
		{
		}
		~DispatchScope() { DispatchingHere = Previous; }

		DispatchScope(const DispatchScope&) = delete;
		DispatchScope& operator=(const DispatchScope&) = delete;

	private:
		const LoggingProvider* Previous;
	};
}

LoggingProvider::LoggingProvider()
	: Threshold(kNothingListens)
{
}

LoggingProvider::~LoggingProvider() = default;

void LoggingProvider::AddSink(std::unique_ptr<ILogSink> sink)
{
	assert(sink != nullptr);
	const std::scoped_lock lock(Mutex);
	Sinks.push_back(std::move(sink));
	RefreshThreshold();
}

void LoggingProvider::RemoveSinks()
{
	const std::scoped_lock lock(Mutex);
	Sinks.clear();
	RefreshThreshold();
}

void LoggingProvider::SetMinLevel(LogLevel level)
{
	const std::scoped_lock lock(Mutex);
	MinLevel = level;
	RefreshThreshold();
}

LogLevel LoggingProvider::GetMinLevel() const
{
	const std::scoped_lock lock(Mutex);
	return MinLevel;
}

Logger& LoggingProvider::GetLogger(std::string_view category)
{
	assert(DispatchingHere != this && "a log sink must not log");
	const std::scoped_lock lock(Mutex);
	if (const auto found = Loggers.find(category); found != Loggers.end())
		return *found->second;
	std::string name(category);
	auto logger = std::make_unique<Logger>(*this, name);
	return *Loggers.emplace(std::move(name), std::move(logger)).first->second;
}

void LoggingProvider::Dispatch(LogLevel level, std::string_view category, std::string_view message)
{
	assert(DispatchingHere != this && "a log sink must not log");
	if (DispatchingHere == this)
		return;

	const std::scoped_lock lock(Mutex);
	const DispatchScope dispatching(*this);
	const LogRecord record{
		.Time = std::chrono::system_clock::now(),
		.Sequence = NextSequence++,
		.Level = level,
		.Category = category,
		.Message = message,
	};
	for (const std::unique_ptr<ILogSink>& sink : Sinks)
		sink->Write(record);
}

void LoggingProvider::RefreshThreshold()
{
	Threshold.store(Sinks.empty() ? kNothingListens : static_cast<int>(MinLevel), std::memory_order_relaxed);
}
