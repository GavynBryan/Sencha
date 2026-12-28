#include "rehearsal/LogicRehearsalDesk.h"

#include "LogicWorkbench.h"
#include "actions/ActionOffer.h"
#include "data/DataDocument.h"
#include "rehearsal/KeptRehearsal.h"
#include "rehearsal/RehearsalCheck.h"
#include "replay/LogicReplayDesk.h"
#include "text/TextFilterMatch.h"
#include "workspaces/ExplorerTable.h"
#include "workspaces/facets/SelectionFacet.h"

#include <assets/runtime/RuntimeAssets.h>
#include <core/io/FileBytes.h>

#include <SDL3/SDL_keycode.h>

#include <format>
#include <system_error>
#include <utility>

namespace
{
constexpr std::string_view kRehearse = "logic.rehearsal.begin";
constexpr std::string_view kStartOver = "logic.rehearsal.start_over";
constexpr std::string_view kKeep = "logic.rehearsal.keep";
constexpr std::string_view kCheck = "logic.rehearsal.check";
constexpr std::string_view kExplorer = "logic_rehearsals";

bool IsFileName(std::string_view name)
{
    return !name.empty() && name.find_first_of("/\\:*?\"<>|") == std::string_view::npos && !name.starts_with('.');
}
} // namespace

LogicRehearsalDesk::LogicRehearsalDesk(Host host)
    : Around(std::move(host))
    , Asks(Around.Prompts.MakeAsker())
    , Overview(Rehearsal, Around.Workbench.Documents.Store(), Around.Replays)
    , Happenings(Rehearsal, Around.Workbench.Documents.Store())
    , Decisions(Rehearsal, Around.Workbench.Documents.Store())
    , Progress(Rehearsal, Around.Workbench.Documents.Store(), Around.Replays)
    , Cast(Rehearsal, Around.Workbench.Documents.Store())
{
}

void LogicRehearsalDesk::Offer(ActionCatalog& catalog, ActionContext& context, ExplorerTable& explorers)
{
    const auto isRehearsing = [this] { return Rehearsal != nullptr; };
    OfferAction(catalog, context,
                { .Id = std::string(kRehearse), .Label = "Rehearse This Graph", .Category = "Rehearsal",
                  .DefaultChords = { { SDLK_T, {} } } },
                { .Invoke =
                      [this] {
                          Rehearse({ .Graph = std::string(Around.Workbench.Graph()->VirtualPath()),
                                     .TickRate = Around.TickRate });
                      },
                  .Enabled = [this] { return Around.Workbench.Graph() != nullptr; } });
    OfferAction(catalog, context,
                { .Id = std::string(kStartOver), .Label = "Start the Rehearsal Over", .Category = "Rehearsal" },
                { .Invoke = [this] { Rehearsal->StartOver(); }, .Enabled = isRehearsing });
    OfferAction(catalog, context,
                { .Id = std::string(kKeep), .Label = "Keep as a Test...", .Category = "Rehearsal" },
                { .Invoke = [this] { AskForName(); },
                  .Enabled = [this] { return Rehearsal != nullptr && Rehearsal->Stage().Problem().empty(); } });
    OfferAction(catalog, context,
                { .Id = std::string(kCheck), .Label = "Check Every Rehearsal", .Category = "Rehearsal" },
                { .Invoke = [this, &explorers] {
                     CheckAll();
                     // How each went is told there.
                     explorers.Ask(kExplorer);
                 } });
    OfferExplorer(catalog, context, explorers);
}

void LogicRehearsalDesk::OfferExplorer(ActionCatalog& catalog, ActionContext& context, ExplorerTable& explorers)
{
    explorers.Offer(catalog, context,
                    { .Id = std::string(kExplorer), .Title = "Rehearsals", .Icon = IconId::Folder,
                      .Chords = { { SDLK_K, {} } },
                      .Explore = [this](const ExplorerQuery& query) { return ExploreKept(query); },
                      .Choose =
                          [this](std::string_view key, ExplorerChoice, std::size_t) {
                              if (std::string error; !Open(std::filesystem::path(key), error))
                                  Asks.Tell("The rehearsal was not opened", std::move(error));
                          } });
}

ExplorerPage LogicRehearsalDesk::ExploreKept(const ExplorerQuery& query) const
{
    ExplorerPage page;
    page.Actions = { std::string(kRehearse), std::string(kKeep), std::string(kCheck) };
    page.Empty = "No rehearsal is kept yet: rehearse a graph (T), then keep it as a test.";
    for (const std::filesystem::path& file : KeptRehearsalsIn(Around.Folder))
    {
        const std::string name = file.stem().string();
        if (!TextFilterMatch(name, query.Filter) || !CountOnPage(page, query))
            continue;
        const std::optional<std::string> verdict = VerdictOn(file);
        page.Items.push_back({ .Key = file.string(), .Label = name, .Current = Rehearsal != nullptr && name == Name,
                               .Note = !verdict ? "" : verdict->empty() ? "goes as it was kept" : *verdict });
    }
    return page;
}

void LogicRehearsalDesk::Rehearse(RehearsalScript script)
{
    End();
    Rehearsal = std::make_shared<LogicRehearsal>(Around.Assets, Around.Vocabulary, std::move(script));
    RanAtRevision = Around.Workbench.Documents.Store().Revision();
    IsLateEditIn = false;
    Around.Replays.Watch(Rehearsal);
}

void LogicRehearsalDesk::End()
{
    Rehearsal.reset();
    Name.clear();
    Happenings.Forget();
    Decisions.Forget();
}

bool LogicRehearsalDesk::Open(const std::filesystem::path& file, std::string& error)
{
    std::optional<KeptRehearsal> kept = LoadKeptRehearsal(file, Around.Assets, error);
    if (!kept)
        return false;
    if (!Around.OpenGraph(kept->Script.Graph))
    {
        error = std::format("{} does not open.", kept->Script.Graph);
        return false;
    }
    Rehearse(std::move(kept->Script));
    Name = file.stem().string();
    return true;
}

void LogicRehearsalDesk::AskForName()
{
    Asks.Ask({ .Title = "Keep this rehearsal as a test",
               .Message = "From now on the graph is expected to do all that it did here when the same is done to it.",
               .Choices = { { .Key = "keep", .Label = "Keep" }, { .Key = "cancel", .Label = "Cancel" } },
               .Field = Name,
               .Answer = [this](std::string_view key, std::string_view written) {
                   if (key == "keep")
                       KeepUnlessTaken(std::string(written));
               } });
}

std::filesystem::path LogicRehearsalDesk::FileOf(std::string_view name) const
{
    return Around.Folder / std::format("{}{}", name, kKeptRehearsalExtension);
}

void LogicRehearsalDesk::KeepUnlessTaken(std::string name)
{
    std::error_code error;
    const bool isTaken = IsFileName(name) && name != Name && std::filesystem::exists(FileOf(name), error);
    if (!isTaken)
        return KeepOrTell(name);
    Asks.Ask({ .Title = std::format("Replace {}?", name),
               .Message = "Another rehearsal is kept by that name. What it expects would be lost.",
               .Choices = { { .Key = "replace", .Label = "Replace", .Tone = ActionTone::Destructive },
                            { .Key = "cancel", .Label = "Cancel" } },
               .Answer = [this, name](std::string_view key, std::string_view) {
                   if (key == "replace")
                       KeepOrTell(name);
               } });
}

void LogicRehearsalDesk::KeepOrTell(std::string_view name)
{
    if (std::string error; !KeepAs(name, error))
        Asks.Tell("The rehearsal was not kept", std::move(error));
}

bool LogicRehearsalDesk::KeepAs(std::string_view name, std::string& error)
{
    if (Rehearsal == nullptr || !IsFileName(name))
    {
        error = Rehearsal == nullptr ? "Nothing is rehearsed." : "That cannot be the name of a file.";
        return false;
    }
    if (const std::string& problem = Rehearsal->Stage().Problem(); !problem.empty())
    {
        error = std::format("The graph does not run: {}", problem);
        return false;
    }
    error = WhyNotWhole(Rehearsal->Stage().Recording());
    if (!error.empty())
        return false;
    const KeptRehearsal kept{ .Script = Rehearsal->Script(), .Expects = RehearsedDeedsIn(Rehearsal->Stage().Recording()) };
    const std::filesystem::path file = FileOf(name);
    if (!WriteFileTextMakingFolders(file, KeptRehearsalText(kept, Around.Assets.Registry)))
    {
        error = std::format("{} cannot be written.", file.string());
        return false;
    }
    Name = name;
    Verdicts.erase(file);
    return true;
}

void LogicRehearsalDesk::CheckAll()
{
    Verdicts.clear();
    const std::vector<std::filesystem::path> files = KeptRehearsalsIn(Around.Folder);
    ToCheck.assign(files.begin(), files.end());
}

void LogicRehearsalDesk::CheckNext()
{
    if (ToCheck.empty())
        return;
    const std::filesystem::path file = std::move(ToCheck.front());
    ToCheck.pop_front();
    std::string error;
    const std::optional<KeptRehearsal> kept = LoadKeptRehearsal(file, Around.Assets, error);
    if (!kept)
    {
        Verdicts[file] = std::move(error);
        return;
    }
    // An edit that was not saved reaches the graph only once it is loaded.
    const AssetLease graph = Around.Assets.Assets.LoadLease(kept->Script.Graph, AssetType::Data);
    IsLateEditIn |= Around.Workbench.Documents.Store().PushWaiting();
    Verdicts[file] = CheckRehearsal(*kept, Around.Assets, Around.Vocabulary);
}

std::optional<std::string> LogicRehearsalDesk::VerdictOn(const std::filesystem::path& file) const
{
    const auto found = Verdicts.find(file);
    return found != Verdicts.end() ? std::optional(found->second) : std::nullopt;
}

void LogicRehearsalDesk::Advance()
{
    CheckNext();
    if (Rehearsal != nullptr && !Around.Replays.IsWatching(*Rehearsal))
        End();
    if (Rehearsal == nullptr)
        return;
    const std::uint64_t revision = Around.Workbench.Documents.Store().Revision();
    const bool isEdited = std::exchange(RanAtRevision, revision) != revision;
    if (std::exchange(IsLateEditIn, false) || isEdited)
        Rehearsal->RunAgain();
    // In this order: finding out what could happen asks the graph's questions, which Decisions then lists.
    Happenings.Follow();
    Decisions.Follow();
}

void LogicRehearsalDesk::AppendSections(std::vector<PropertySection>& sections)
{
    if (Rehearsal == nullptr)
        return;
    sections.push_back({ .Heading = "Rehearsal", .Source = &Overview });
    if (!Around.Replays.LookingBackAt())
    {
        sections.push_back({ .Heading = "Make Something Happen", .Source = &Happenings });
        sections.push_back({ .Heading = "Decide What It Is Told", .Source = &Decisions });
    }
    sections.push_back({ .Heading = "Where It Stands", .Source = &Progress });
    sections.push_back({ .Heading = "Who Takes Part", .Source = &Cast });
}
