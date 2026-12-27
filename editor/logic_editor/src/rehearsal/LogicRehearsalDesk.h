#pragma once

#include "prompts/PromptQueue.h"
#include "rehearsal/LogicRehearsal.h"
#include "rehearsal/RehearsalCastSection.h"
#include "rehearsal/RehearsalDecisionsSection.h"
#include "rehearsal/RehearsalHappeningsSection.h"
#include "rehearsal/RehearsalOverviewSection.h"
#include "rehearsal/RehearsalProgressSection.h"
#include "workspaces/facets/ExplorerFacet.h"

#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class ActionCatalog;
class ActionContext;
class ExplorerTable;
class LogicReplayDesk;
class LogicWorkbench;
struct PropertySection;
struct RuntimeAssets;

// Rehearsing in the Kairo workspace: the actions that begin one, keep it as a test and check those that were kept, and
// what a person does to it on the card. The replay desk shows what it did.
class LogicRehearsalDesk
{
public:
    struct Host
    {
        LogicWorkbench& Workbench;
        LogicReplayDesk& Replays;
        PromptQueue& Prompts;
        RuntimeAssets& Assets;
        // As GameVocabularyOf gives it.
        std::function<void(World&)> Vocabulary;
        // The game's own, for a rehearsal that begins here.
        double TickRate = 60.0;
        // Where the project keeps its rehearsals.
        std::filesystem::path Folder;
        // Opens the graph at an asset path, and answers whether it could.
        std::function<bool(const std::string& asset)> OpenGraph;
    };

    explicit LogicRehearsalDesk(Host host);

    void Offer(ActionCatalog& catalog, ActionContext& context, ExplorerTable& explorers);

    // An edit that waited for its document to be loaded has reached it. One to a document that is loaded already does so
    // at once, and shows in the documents' Revision.
    void NoteContentChanged() { IsLateEditIn = true; }
    // Before the replay desk's, which then shows what this came to.
    void Advance();
    void AppendSections(std::vector<PropertySection>& sections);

    // Null while nothing is rehearsed.
    [[nodiscard]] LogicRehearsal* Rehearsed() const { return Rehearsal.get(); }
    void Rehearse(RehearsalScript script);
    // False, with why, for a file that holds none and a graph that does not open.
    [[nodiscard]] bool Open(const std::filesystem::path& file, std::string& error);
    // In place of any that has the name. False, with why, for a name that is no file's, a graph that does not run and a
    // file that cannot be written.
    [[nodiscard]] bool KeepAs(std::string_view name, std::string& error);
    // One is checked in each Advance.
    void CheckAll();
    [[nodiscard]] bool IsChecking() const { return !ToCheck.empty(); }
    // What the check of `file` came to: empty for one that went as it was kept. None while it was not checked.
    [[nodiscard]] std::optional<std::string> VerdictOn(const std::filesystem::path& file) const;

private:
    void OfferExplorer(ActionCatalog& catalog, ActionContext& context, ExplorerTable& explorers);
    [[nodiscard]] ExplorerPage ExploreKept(const ExplorerQuery& query) const;
    void AskForName();
    // Asks first where another rehearsal has that name.
    void KeepUnlessTaken(std::string name);
    void KeepOrTell(std::string_view name);
    [[nodiscard]] std::filesystem::path FileOf(std::string_view name) const;
    void End();
    void CheckNext();

    Host Around;
    PromptQueue::Asker Asks;
    std::shared_ptr<LogicRehearsal> Rehearsal;
    // What it is kept as, or was opened from; empty for neither.
    std::string Name;
    RehearsalOverviewSection Overview;
    RehearsalHappeningsSection Happenings;
    RehearsalDecisionsSection Decisions;
    RehearsalProgressSection Progress;
    RehearsalCastSection Cast;
    std::deque<std::filesystem::path> ToCheck;
    std::map<std::filesystem::path, std::string> Verdicts;
    // The Revision of the documents that the graph was last run at.
    std::uint64_t RanAtRevision = 0;
    bool IsLateEditIn = false;
};
