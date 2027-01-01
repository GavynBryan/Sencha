#include "map/BoxNotes.h"

#include "map/BoxMapLayout.h"
#include "text/WrapWords.h"

#include <algorithm>
#include <format>
#include <utility>

namespace
{
constexpr std::size_t kProblemLines = 2;
} // namespace

std::vector<std::string> WrapForBox(const MapBox& box, std::string_view text, std::size_t mostLines)
{
    constexpr float kLetter = MapBoxMetrics::kFont * kLowercaseWidth;
    return WrapWords(text, (box.Width - 2.0f * MapBoxMetrics::kPadding) / kLetter, mostLines);
}

void TitleBox(MapBox& box, std::string_view text, std::size_t mostLines)
{
    std::vector<std::string> lines = WrapForBox(box, text, mostLines);
    lines.resize(std::max<std::size_t>(lines.size(), 1));
    box.Title = std::move(lines.front());
    for (std::size_t i = 1; i < lines.size(); ++i)
        box.Notes.push_back({ std::move(lines[i]) });
}

void NoteProblem(MapBox& box, std::string_view problem, MapTone tone)
{
    for (std::string& line : WrapForBox(box, problem, kProblemLines))
        box.Notes.push_back({ std::move(line), tone });
    if (box.Tone != MapTone::Failed)
        box.Tone = tone;
}

void NoteSaidAt(MapBox& box, std::string_view path, std::span<const DataValidationError> said, MapTone tone)
{
    for (const DataValidationError& each : said)
        if (each.Path == path)
            NoteProblem(box, each.Message, tone);
}

void NoteProblemsWithin(MapBox& box, std::string_view path, std::span<const DataValidationError> problems)
{
    const auto count = std::ranges::count_if(problems, [&](const DataValidationError& problem) {
        return problem.Path.size() > path.size() && problem.Path.starts_with(path)
            && (problem.Path[path.size()] == '.' || problem.Path[path.size()] == '[');
    });
    if (count == 0)
        return;
    box.Notes.push_back({ count == 1 ? std::string("1 problem inside") : std::format("{} problems inside", count),
                          MapTone::Failed });
    box.Tone = MapTone::Failed;
}

void CutNotes(MapBox& box, std::size_t most)
{
    if (box.Notes.size() <= most)
        return;
    const std::size_t left = box.Notes.size() - most + 1;
    box.Notes.resize(most - 1);
    box.Notes.push_back({ std::format("and {} more", left), MapTone::Quiet });
}
