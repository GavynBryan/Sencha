#include "map/DecisionStateMap.h"

#include "decision/ExitWords.h"
#include "json/JsonObjectEdit.h"
#include "map/BoxNotes.h"
#include "properties/SettingProperties.h"

#include <algorithm>
#include <format>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
constexpr float kStateWidth = 220.0f;
constexpr std::size_t kTitleLines = 2;
// How many of a state's tactics are told on its box.
constexpr std::size_t kMostNotes = 8;

std::string NameOfTactic(const JsonValue& tactic)
{
    const std::string name = ReadMemberString(tactic, "name");
    return name.empty() ? std::string("\xE2\x80\xA6") : name;
}

// The problems that are in a part of the profile, each at its place by the keys of the map: those of a profile that
// inherits tell a state by its name.
std::vector<DataValidationError> ProblemsByMapKey(const DecisionMapSource& profile)
{
    std::vector<DataValidationError> problems;
    for (const DataValidationError& problem : profile.Problems)
        if (const std::optional<DecisionPartAt> at = FindDecisionPartAt(profile.Data, problem.Path))
            problems.push_back({ .Path = DecisionPartPath(at->Part) + std::string(at->Rest), .Message = problem.Message });
    return problems;
}

class DecisionMapBuilder
{
public:
    explicit DecisionMapBuilder(const DecisionMapSource& profile)
        : Profile(profile)
        , Problems(ProblemsByMapKey(profile))
    {
    }

    BoxMap Build()
    {
        const std::size_t states = JsonElementsOf(FindMember(Profile.Data, "states")).size();
        for (std::size_t state = 0; state < states; ++state)
            AddState(state);
        for (std::size_t state = 0; state < states; ++state)
            AddExits(state, state);
        if (states > 0 && FindDecisionPart(Profile.Data, { .State = std::nullopt, .Exit = 0 }) != nullptr)
        {
            MapBox& box = AddBox({});
            NoteProblemsWithin(box, box.Key, Problems);
            AddExits(std::nullopt, states);
        }
        return std::move(Map);
    }

private:
    [[nodiscard]] bool IsSelected(std::string_view path) const
    {
        return std::ranges::find(Profile.Selected, path) != Profile.Selected.end();
    }

    MapBox& AddBox(const DecisionPart& part)
    {
        MapBox& box = Map.Boxes.emplace_back();
        box.Key = DecisionPartPath(part);
        box.Width = kStateWidth;
        box.Selected = IsSelected(box.Key);
        TitleBox(box, DecisionPartTitle(Profile.Data, part), kTitleLines);
        NoteSaidAt(box, box.Key, Problems, MapTone::Failed);
        return box;
    }

    void AddState(std::size_t index)
    {
        const DecisionPart part{ .State = index, .Exit = std::nullopt };
        const JsonValue& state = *FindDecisionPart(Profile.Data, part);
        MapBox& box = AddBox(part);
        if (DecisionStateStartedIn(Profile.Data) == index)
            box.Notes.push_back({ "It starts here", MapTone::Quiet });
        if (const double stay = state.NumberOr("stay_at_least", 0.0); stay > 0.0)
            box.Notes.push_back({ std::format("Stays at least {} s", NumberText(stay)), MapTone::Quiet });
        const JsonValue::Array& tactics = JsonElementsOf(FindMember(state, "tactics"));
        for (const JsonValue& tactic : tactics)
            box.Notes.push_back({ NameOfTactic(tactic) });
        if (tactics.empty())
            box.Notes.push_back({ "Does nothing", MapTone::Quiet });
        CutNotes(box, kMostNotes);
        NoteProblemsWithin(box, box.Key, Problems);
    }

    // Those of `state`, from the box at `from`.
    void AddExits(std::optional<std::size_t> state, std::size_t from)
    {
        DecisionPart part{ .State = state, .Exit = 0 };
        for (const JsonValue* exit = nullptr; (exit = FindDecisionPart(Profile.Data, part)) != nullptr; ++*part.Exit)
        {
            const std::optional<std::size_t> to = DecisionStateLedTo(Profile.Data, *exit);
            if (!to)
            {
                // One that names no state yet is a problem of its own already.
                if (const std::string named = ReadMemberString(*exit, "to"); !named.empty())
                    NoteProblem(Map.Boxes[from], std::format("{}: leads to \"{}\", which is no state", *part.Exit + 1, named),
                                MapTone::Failed);
                continue;
            }
            std::string path = DecisionPartPath(part);
            const bool selected = IsSelected(path);
            // They are looked at in order, and the first that can be taken is.
            Map.Arrows.push_back({ .Key = std::move(path), .From = from, .To = *to,
                                   .Label = std::format("{}: {}", *part.Exit + 1, WordsForExit(Profile.Names, *exit)),
                                   .Selected = selected });
        }
    }

    const DecisionMapSource& Profile;
    std::vector<DataValidationError> Problems;
    BoxMap Map;
};

void NoteAtState(BoxMap& map, std::size_t state, std::string text)
{
    const auto box = std::ranges::find(map.Boxes, DecisionPartPath({ .State = state, .Exit = std::nullopt }), &MapBox::Key);
    if (box != map.Boxes.end())
        box->Notes.insert(box->Notes.begin(), { std::move(text), MapTone::Live });
}
} // namespace

BoxMap MapDecisionStates(const DecisionMapSource& profile)
{
    return DecisionMapBuilder(profile).Build();
}

void MarkDecisionMoment(BoxMap& map, const DecisionMoment& moment)
{
    NoteAtState(map, moment.To, moment.Does.empty() ? std::string("Here it does nothing") : std::format("Here it does {}", moment.Does));
    if (!moment.Taken.empty())
        NoteAtState(map, moment.From, "It leaves here");
    for (const DecisionPart& taken : moment.Taken)
        if (const auto exit = std::ranges::find(map.Arrows, DecisionPartPath(taken), &MapArrow::Key); exit != map.Arrows.end())
            exit->Tone = MapTone::Live;
}
