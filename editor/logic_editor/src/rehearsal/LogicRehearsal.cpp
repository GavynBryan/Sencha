#include "rehearsal/LogicRehearsal.h"

#include <assets/runtime/RuntimeAssets.h>

#include <algorithm>
#include <iterator>
#include <ranges>
#include <span>
#include <utility>

LogicRehearsal::LogicRehearsal(RuntimeAssets& assets, std::function<void(World&)> vocabulary, RehearsalScript script)
    : Assets(assets)
    , Vocabulary(std::move(vocabulary))
{
    Begin(std::move(script));
}

void LogicRehearsal::Begin(RehearsalScript script)
{
    CurrentScript = std::move(script);
    GraphHeld = {};
    Clock.Restart();
    RunTo(CurrentScript.End);
}

void LogicRehearsal::RunTo(std::uint64_t tick)
{
    Clock.RunTo(tick);
    NoteEnd();
}

void LogicRehearsal::NoteEnd()
{
    if (CurrentStage->Problem().empty())
        CurrentScript.End = Clock.Now();
}

void LogicRehearsal::AddActs(std::vector<RehearsalAct> acts, std::uint64_t tick)
{
    for (RehearsalAct& act : acts)
    {
        act.Tick = tick;
        CurrentScript.Acts.push_back(std::move(act));
    }
}

void LogicRehearsal::Act(std::vector<RehearsalAct> acts)
{
    if (!CanGoOn())
        return;
    AddActs(std::move(acts), Now() + 1);
    RunTo(Now() + 1);
}

void LogicRehearsal::GoBackTo(std::uint64_t tick)
{
    std::erase_if(CurrentScript.Acts, [&](const RehearsalAct& done) { return done.Tick > tick; });
    RunTo(std::min(tick, Now()));
}

void LogicRehearsal::ActTogether(std::vector<RehearsalAct> acts)
{
    if (CurrentScript.Acts.empty())
        return Act(std::move(acts));
    if (!CurrentStage->Problem().empty())
        return;
    AddActs(std::move(acts), CurrentScript.Acts.back().Tick);
    RunAgain();
}

void LogicRehearsal::Undo(std::size_t act)
{
    if (act >= CurrentScript.Acts.size())
        return;
    CurrentScript.Acts.erase(std::next(CurrentScript.Acts.begin(), static_cast<std::ptrdiff_t>(act)));
    RunAgain();
}

void LogicRehearsal::StartOver()
{
    CurrentScript.Acts.clear();
    CurrentScript.End = 0;
    Clock.Restart();
}

void LogicRehearsal::SetCount(const std::string& slot, std::uint32_t count)
{
    CurrentScript.Counts[slot] = count;
    RunAgain();
}

void LogicRehearsal::SetComponents(const std::string& slot, std::vector<std::string> components)
{
    if (components.empty())
        CurrentScript.Components.erase(slot);
    else
        CurrentScript.Components[slot] = std::move(components);
    RunAgain();
}

void LogicRehearsal::SetOwnComponents(std::vector<std::string> components)
{
    CurrentScript.OwnComponents = std::move(components);
    RunAgain();
}

void LogicRehearsal::SetSettings(JsonValue settings)
{
    CurrentScript.Settings = std::move(settings);
    RunAgain();
}

void LogicRehearsal::RunAgain()
{
    Clock.Restart();
    RunTo(CurrentScript.End);
}

void LogicRehearsal::GoOn(std::uint64_t ticks)
{
    RunTo(Now() + ticks);
}

bool LogicRehearsal::GoOnToNext()
{
    const std::vector<PlayRecord>& records = CurrentStage->Recording().Records();
    const std::size_t before = records.size();
    for (std::uint64_t looked = 0; looked < kFarthestLook && records.size() == before; ++looked)
        Clock.Step();
    NoteEnd();
    return records.size() != before;
}

bool LogicRehearsal::Rebuild()
{
    if (PreviousStage == nullptr)
        PreviousStage = std::move(CurrentStage);
    if (!GraphHeld.IsValid())
        GraphHeld = Assets.Assets.LoadLease(CurrentScript.Graph, AssetType::Data);
    CurrentStage = std::make_unique<RehearsalStage>(Assets, Vocabulary, CurrentScript);
    return CurrentStage->Problem().empty();
}

LogicRehearsal::NothingKept LogicRehearsal::Run(std::uint64_t tick)
{
    const auto acts = std::ranges::equal_range(CurrentScript.Acts, tick, {}, &RehearsalAct::Tick);
    CurrentStage->Run(tick, std::span<const RehearsalAct>(acts.begin(), acts.end()));
    return {};
}

LogicRehearsal::Added LogicRehearsal::ReadOn()
{
    const bool isAnother = std::exchange(PreviousStage, nullptr) != nullptr;
    const std::pair now{ Recording().Records().size(), Recording().LastTick() };
    const bool isMore = std::exchange(LastRead, now) != now;
    if (isAnother)
        return Added::Another;
    return isMore ? Added::More : Added::Nothing;
}
