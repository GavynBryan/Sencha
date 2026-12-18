#pragma once

#include <core/logging/ILogSink.h>

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

// Keeps every message logged, for a test to look through once the logging is done.
class CapturedLog final : public ILogSink
{
public:
    struct Line
    {
        LogLevel Level = LogLevel::Info;
        std::string Category;
        std::string Message;
    };

    void Write(const LogRecord& record) override
    {
        Lines.push_back({ record.Level, std::string(record.Category), std::string(record.Message) });
    }

    [[nodiscard]] std::vector<std::string> Warnings() const { return At(LogLevel::Warning); }
    [[nodiscard]] std::vector<std::string> Errors() const { return At(LogLevel::Error); }

    // What one logger said, at every level.
    [[nodiscard]] std::vector<std::string> From(std::string_view category) const
    {
        return Where([&](const Line& line) { return line.Category == category; });
    }

    // How many messages mention `text`.
    [[nodiscard]] std::size_t Count(std::string_view text) const
    {
        return static_cast<std::size_t>(
            std::ranges::count_if(Lines, [&](const Line& line) { return line.Message.find(text) != std::string::npos; }));
    }
    [[nodiscard]] std::size_t Count(LogLevel level, std::string_view text) const
    {
        return static_cast<std::size_t>(std::ranges::count_if(
            Lines, [&](const Line& line) { return line.Level == level && line.Message.find(text) != std::string::npos; }));
    }

    std::vector<Line> Lines;

private:
    [[nodiscard]] std::vector<std::string> At(LogLevel level) const
    {
        return Where([&](const Line& line) { return line.Level == level; });
    }

    template <typename Matches>
    [[nodiscard]] std::vector<std::string> Where(Matches matches) const
    {
        std::vector<std::string> messages;
        for (const Line& line : Lines)
            if (matches(line))
                messages.push_back(line.Message);
        return messages;
    }
};
