#include <core/text/LocalTimeText.h>

#include <array>
#include <ctime>

std::string LocalTimeText(std::chrono::system_clock::time_point time, const char* format)
{
	const std::time_t seconds = std::chrono::system_clock::to_time_t(time);
	std::tm local{};
#ifdef _WIN32
	localtime_s(&local, &seconds);
#else
	localtime_r(&seconds, &local);
#endif
	std::array<char, 128> text{};
	const std::size_t length = std::strftime(text.data(), text.size(), format, &local);
	return std::string(text.data(), length);
}
