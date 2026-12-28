#pragma once

#include "preview/FixedTickPreview.h"
#include "recording/PlayRecordingFeed.h"
#include "rehearsal/RehearsalScript.h"
#include "rehearsal/RehearsalStage.h"

#include <assets/runtime/AssetSystem.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

struct RuntimeAssets;

// A graph run with no level, a tick at a time, with a person in the place of everything around it. What it did is a
// recording like a game's, so looking back at a moment runs nothing again; doing something at one does.
class LogicRehearsal final : public PlayRecordingFeed
{
public:
    // How many ticks GoOnToNext looks through for the next thing to happen.
    static constexpr std::uint64_t kFarthestLook = 3'600;

    // `vocabulary` as PreviewWorld takes it.
    LogicRehearsal(RuntimeAssets& assets, std::function<void(World&)> vocabulary, RehearsalScript script);

    // `script` from its beginning to its end.
    void Begin(RehearsalScript script);
    // It ends where the graph last ran.
    [[nodiscard]] const RehearsalScript& Script() const { return CurrentScript; }

    // All on the next tick, in this order. Nothing, once it goes no further.
    void Act(std::vector<RehearsalAct> acts);
    // On the same tick as what was done last, after it, as if they always had been; or as Act, when nothing was.
    void ActTogether(std::vector<RehearsalAct> acts);
    // `tick` is the last again: whatever was done or happened later never was.
    void GoBackTo(std::uint64_t tick);
    // As if it had never been done, to where the rehearsal is now.
    void Undo(std::size_t act);
    void StartOver();
    void SetCount(const std::string& slot, std::uint32_t count);
    void SetComponents(const std::string& slot, std::vector<std::string> components);
    // Those of the entity the graph is on.
    void SetOwnComponents(std::vector<std::string> components);
    void SetSettings(JsonValue settings);
    // The graph, or what it names, is another: the same acts, to where the rehearsal is now. While the graph does not
    // run that place is kept for one that does.
    void RunAgain();

    [[nodiscard]] std::uint64_t Now() const { return Clock.Now(); }
    // As it stands now. Another one once anything is run again.
    [[nodiscard]] RehearsalStage& Stage() const { return *CurrentStage; }

    Added ReadOn() override;
    // Whoever shows this keeps places in it, so after a rerun it is still the run before, until ReadOn has told that there
    // is another. For what the graph did by now, ask Stage.
    [[nodiscard]] const PlayRecordingReader& Recording() const override { return (PreviousStage ? *PreviousStage : *CurrentStage).Recording(); }
    [[nodiscard]] bool CanGoOn() const override { return CurrentStage->Problem().empty() && Now() < kLongestRehearsal; }
    void GoOn(std::uint64_t ticks) override;
    bool GoOnToNext() override;

private:
    // What a tick did is in the recording.
    struct NothingKept
    {
    };
    bool Rebuild();
    void AddActs(std::vector<RehearsalAct> acts, std::uint64_t tick);
    void RunTo(std::uint64_t tick);
    void NoteEnd();
    NothingKept Run(std::uint64_t tick);

    RuntimeAssets& Assets;
    std::function<void(World&)> Vocabulary;
    // It stays loaded, whoever else has it open. Tried again in each run until it loads.
    AssetLease GraphHeld;
    RehearsalScript CurrentScript;
    std::unique_ptr<RehearsalStage> CurrentStage;
    // The run whose recording is still being shown. Null when that is the current one.
    std::unique_ptr<RehearsalStage> PreviousStage;
    // How many records there were, and the last tick.
    std::pair<std::size_t, std::uint64_t> LastRead{};
    FixedTickPreview<NothingKept> Clock{ { .Rebuild = [this] { return Rebuild(); },
                                           .CanRun = [this] { return CanGoOn(); },
                                           .Run = [this](std::uint64_t tick) { return Run(tick); } } };
};
