#pragma once

#include "prompts/PromptQueue.h"
#include "replay/LogicReplay.h"
#include "replay/LogicReplayExplorers.h"
#include "replay/LogicReplayProperties.h"
#include "replay/LogicReplayTimeline.h"
#include "workspaces/WorkspaceTimeline.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

class ActionCatalog;
class ActionContext;
class ExplorerTable;
class LogicWorkbench;
struct BoxMap;
struct PropertySection;

// Recordings of play in the Kairo workspace: the actions and explorers that open and play one, its clock, and what
// it puts on the map and the card of the graph on show.
class LogicReplayDesk final : public IWorkspaceTimeline
{
public:
    struct Host
    {
        LogicWorkbench& Workbench;
        PromptQueue& Prompts;
        // Where the editor's own play sessions are recorded.
        std::filesystem::path Folder;
        // Opens the graph at an asset path, and answers whether it could.
        std::function<bool(const std::string& asset)> OpenGraph;
        // Brings the part of it with this key into view, selected.
        std::function<void(std::string_view key)> Reveal;
    };

    explicit LogicReplayDesk(Host host);

    void Offer(ActionCatalog& catalog, ActionContext& context, ExplorerTable& explorers);

    // Reads on and plays on. Whoever looks into the state it is in goes with it to the next.
    void Advance(double wallSeconds);
    // Marks what the graph on show had done; nothing while no recording holds it.
    void Mark(BoxMap& map) const;
    // Moves on whenever Mark would mark otherwise.
    [[nodiscard]] std::uint64_t Revision() const { return Replay.Revision(); }
    void AppendSection(std::vector<PropertySection>& sections);

    [[nodiscard]] WorkspaceTimelineFacet Facet() override { return Timeline.Of(Replay); }
    void Scrub(double time, TimelineDrag drag) override;
    void MoveMark(std::string_view, double, TimelineDrag) override {}
    void Pick(std::string_view key) override;

    // False, with the reason, for a file that is no recording.
    [[nodiscard]] bool Open(const std::filesystem::path& file, std::string& error);
    // A recording that is no file, from its end.
    void Watch(std::shared_ptr<PlayRecordingFeed> feed) { Replay.Watch(std::move(feed)); }
    void Close() { Replay.Close(); }
    void GoLive() { Replay.GoLive(); }
    [[nodiscard]] bool IsWatching(const PlayRecordingFeed& feed) const { return Replay.IsWatching(feed); }
    // The moment shown; none while that is the end.
    [[nodiscard]] std::optional<std::uint64_t> LookingBackAt() const
    {
        return Replay.IsLive() ? std::nullopt : std::optional(Replay.Moment());
    }
    void GoToMoment(std::uint64_t tick);
    // To the moment of a record, with the graph that did it open at what of it did.
    void GoToRecord(std::size_t record);

private:
    void OfferFiles(ActionCatalog& catalog, ActionContext& context);
    void OfferTransport(ActionCatalog& catalog, ActionContext& context);
    void OfferExplorers(ActionCatalog& catalog, ActionContext& context, ExplorerTable& explorers);
    void AskForFile();
    void OpenOrSayWhy(const std::filesystem::path& file);
    void ShowLane(std::uint32_t lane);
    void FollowTheGraphOnShow();
    // Into the state the graph has gone to, for whoever was looking into the one it was in.
    void KeepInside();
    void NoteWhereItIs();

    Host Around;
    PromptQueue::Asker Asks;
    LogicReplay Replay;
    LogicReplayTimeline Timeline;
    LogicReplayProperties Properties;
    TreeOutline Recordings;
    LogicHappenedList Happened;
    // Where it was before the drag that goes on, for one that is given up.
    std::optional<LogicReplay::Whereabouts> BeforeDrag;
    // The recording and the lane that were shown when this last looked, and the state that was in.
    std::uint64_t WasOpening = 0;
    std::optional<std::uint32_t> WasOf;
    std::string WasIn;
};
