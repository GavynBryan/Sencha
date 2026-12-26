#include "replay/LogicReplayDesk.h"

#include "LogicWorkbench.h"
#include "actions/ActionOffer.h"
#include "data/DataDocument.h"
#include "map/LogicMapKeys.h"
#include "replay/LogicReplayMarks.h"
#include "workspaces/ExplorerTable.h"
#include "workspaces/facets/SelectionFacet.h"

#include <logic/graph/LogicGraphRecording.h>

#include <SDL3/SDL_keycode.h>

#include <algorithm>
#include <format>
#include <utility>

namespace
{
constexpr std::string_view kOpen = "logic.recording.open";
constexpr std::string_view kLatest = "logic.recording.latest";
constexpr std::string_view kClose = "logic.recording.close";
constexpr std::string_view kRecordingsExplorer = "logic_recordings";
constexpr std::string_view kHappenedExplorer = "logic_happened";
} // namespace

LogicReplayDesk::LogicReplayDesk(Host host)
    : Around(std::move(host))
    , Asks(Around.Prompts.MakeAsker())
    , Properties(Replay, Around.Workbench)
{
}

void LogicReplayDesk::Offer(ActionCatalog& catalog, ActionContext& context, ExplorerTable& explorers)
{
    OfferFiles(catalog, context);
    OfferTransport(catalog, context);
    OfferExplorers(catalog, context, explorers);
}

void LogicReplayDesk::OfferFiles(ActionCatalog& catalog, ActionContext& context)
{
    OfferAction(catalog, context,
                { .Id = std::string(kLatest), .Label = "Follow the Latest Play", .Category = "Recording",
                  .DefaultChords = { { SDLK_R, {} } } },
                { .Invoke = [this] {
                    const std::optional<std::filesystem::path> latest = LatestRecordingIn(Around.Folder);
                    latest ? OpenOrSayWhy(*latest) : SayWhyNot("No play session has been recorded yet: press Play first.");
                } });
    OfferAction(catalog, context,
                { .Id = std::string(kOpen), .Label = "Open a Recording...", .Category = "Recording" },
                { .Invoke = [this] { AskForFile(); } });
    OfferAction(catalog, context,
                { .Id = std::string(kClose), .Label = "Close the Recording", .Category = "Recording" },
                { .Invoke = [this] { Replay.Close(); }, .Enabled = [this] { return Replay.IsOpen(); } });
}

void LogicReplayDesk::OfferTransport(ActionCatalog& catalog, ActionContext& context)
{
    const auto offer = [&](std::string id, std::string label, std::vector<KeyChord> chords,
                           std::function<void()> invoke, std::function<bool()> checked = {}) {
        OfferAction(catalog, context,
                    { .Id = std::move(id), .Label = std::move(label), .Category = "Timeline",
                      .DefaultChords = std::move(chords) },
                    { .Invoke = std::move(invoke), .Enabled = [this] { return Replay.IsOpen(); },
                      .Checked = std::move(checked) });
    };
    offer("timeline.play", "Play", { { SDLK_SPACE, {} } },
          [this] { Replay.IsPlaying() ? Replay.Pause() : Replay.Play(); }, [this] { return Replay.IsPlaying(); });
    offer("timeline.restart", "Restart", { { SDLK_HOME, {} } }, [this] { Replay.GoTo(Replay.Recording().FirstTick()); });
    offer("timeline.step_back", "Step Back", { { SDLK_COMMA, {} } }, [this] { Replay.StepBack(); });
    offer("timeline.step_forward", "Step Forward", { { SDLK_PERIOD, {} } }, [this] { Replay.StepForward(); });
    offer("timeline.slower", "Slower", { { SDLK_LEFTBRACKET, {} } }, [this] { Replay.SetSpeed(Replay.Speed() * 0.5); });
    offer("timeline.faster", "Faster", { { SDLK_RIGHTBRACKET, {} } }, [this] { Replay.SetSpeed(Replay.Speed() * 2.0); });
    offer("timeline.live", "Back to Live", { { SDLK_END, {} } }, [this] { Replay.GoLive(); });
}

void LogicReplayDesk::OfferExplorers(ActionCatalog& catalog, ActionContext& context, ExplorerTable& explorers)
{
    explorers.Offer(catalog, context,
                    { .Id = std::string(kRecordingsExplorer), .Title = "Recordings", .Icon = IconId::Folder,
                      .Chords = { { SDLK_P, {} } },
                      .Explore =
                          [this](const ExplorerQuery& query) {
                              ExplorerPage page =
                                  Recordings.Explore(LogicRecordingNodes(Around.Folder, Replay), query);
                              page.Actions = { std::string(kLatest), std::string(kOpen), std::string(kClose) };
                              page.Empty = "Nothing is recorded yet: press Play, or open a recording.";
                              return page;
                          },
                      .Choose =
                          [this](std::string_view key, ExplorerChoice choice, std::size_t) {
                              if (choice == ExplorerChoice::Open)
                              {
                                  Recordings.Flip(key);
                                  return;
                              }
                              const LogicRecordingChosen chosen = LogicRecordingOfNode(key);
                              if (chosen.Lane)
                                  ShowLane(*chosen.Lane);
                              else if (chosen.File != Replay.Source().File())
                                  OpenOrSayWhy(chosen.File);
                          } });
    explorers.Offer(catalog, context,
                    { .Id = std::string(kHappenedExplorer), .Title = "What Happened", .Chords = { { SDLK_H, {} } },
                      .Explore =
                          [this](const ExplorerQuery& query) {
                              ExplorerPage page = Happened.Explore(Replay, query);
                              page.Empty = Replay.IsOpen() ? "Nothing recorded says that." : "No recording is open.";
                              return page;
                          },
                      .Choose =
                          [this](std::string_view key, ExplorerChoice, std::size_t) {
                              if (const std::optional<std::size_t> record = LogicHappenedList::RecordOfItem(key))
                                  GoToRecord(*record);
                          } });
}

void LogicReplayDesk::AskForFile()
{
    Asks.Ask({ .Title = "Open a recording",
               .Message = "The path of a recording of play, which a game writes with recording.start or recording.save.",
               .Choices = { { .Key = "open", .Label = "Open" },
                            { .Key = "cancel", .Label = "Cancel" } },
               .Field = std::string(),
               .Answer = [this](std::string_view key, std::string_view written) {
                   if (key == "open")
                       OpenOrSayWhy(std::string(written));
               } });
}

void LogicReplayDesk::OpenOrSayWhy(const std::filesystem::path& file)
{
    if (std::string error; !Open(file, error))
        SayWhyNot(std::move(error));
}

void LogicReplayDesk::SayWhyNot(std::string why)
{
    Asks.Ask({ .Title = "No recording was opened", .Message = std::move(why),
               .Choices = { { .Key = "cancel", .Label = "Close" } } });
}

bool LogicReplayDesk::Open(const std::filesystem::path& file, std::string& error)
{
    if (!Replay.Open(file, error))
        return false;
    // With no graph on show to follow, the first that ran.
    const std::vector<PlayLane>& lanes = Replay.Recording().Lanes();
    const auto ran = std::ranges::find(lanes, kLogicGraphLane, &PlayLane::Kind);
    if (Around.Workbench.Graph() == nullptr && ran != lanes.end())
        ShowLane(static_cast<std::uint32_t>(ran - lanes.begin()));
    return true;
}

void LogicReplayDesk::ShowLane(std::uint32_t lane)
{
    const std::vector<PlayLane>& lanes = Replay.Recording().Lanes();
    if (lane < lanes.size() && Around.OpenGraph(lanes[lane].Asset))
        Replay.ChooseLane(lane);
}

void LogicReplayDesk::GoToRecord(std::size_t record)
{
    if (record >= Replay.Recording().Records().size())
        return;
    const PlayRecord& chosen = Replay.Recording().Records()[record];
    Replay.GoTo(chosen.Tick);
    if (Replay.Recording().Lanes()[chosen.Lane].Kind != kLogicGraphLane)
        return;
    ShowLane(chosen.Lane);
    const std::string part = chosen.At.substr(0, chosen.At.find('#'));
    if (Replay.Lane() == chosen.Lane && !part.empty())
        Around.Reveal(part);
    // It may be of the state that was left at that moment.
    WasIn = Replay.Playback().State();
}

void LogicReplayDesk::Advance(double wallSeconds)
{
    const DataDocument* graph = Around.Workbench.Graph();
    Replay.ShowGraph(graph != nullptr ? graph->VirtualPath() : std::string_view());
    Replay.Advance(wallSeconds);
    KeepInside();
}

void LogicReplayDesk::KeepInside()
{
    const std::string_view is = Replay.Playback().State();
    if (is == WasIn || is.empty())
        return;
    const std::string was = std::exchange(WasIn, std::string(is));
    const std::optional<std::size_t> inside = Around.Workbench.Inside();
    if (!inside)
        return;
    const std::optional<LogicMapPart> left = ParseLogicMapKey(*Around.Workbench.Data(), was);
    const std::optional<LogicMapPart> entered = ParseLogicMapKey(*Around.Workbench.Data(), is);
    if (left && entered && left->Element.Index == *inside)
        Around.Workbench.Enter(entered->Element.Index);
}

void LogicReplayDesk::Mark(BoxMap& map) const
{
    if (Replay.Lane())
        MarkPlayedOnMap(map, Replay.Playback(),
                        [this](std::uint64_t tick) { return std::format("{:.2f} s", Replay.SecondsOf(tick)); });
}

void LogicReplayDesk::AppendSection(std::vector<PropertySection>& sections)
{
    if (Replay.IsOpen())
        sections.push_back({ .Heading = "Recording", .Source = &Properties });
}

void LogicReplayDesk::Scrub(double time, TimelineDrag drag)
{
    if (drag != TimelineDrag::Cancel && Replay.IsOpen())
        Replay.GoTo(Replay.TickAt(time));
}

void LogicReplayDesk::Pick(std::string_view key)
{
    if (const std::optional<std::uint64_t> tick = LogicReplayTimeline::TickOf(key); tick && Replay.IsOpen())
        Replay.GoTo(*tick);
}
