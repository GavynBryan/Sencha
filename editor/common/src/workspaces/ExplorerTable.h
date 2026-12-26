#pragma once

#include "actions/ActionCatalog.h"
#include "workspaces/facets/ExplorerFacet.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

class ActionContext;

// What an explorer's item takes of a double click, which is sent as a pick, a commit and one more pick.
enum class ExplorerDoubleClick : std::uint8_t
{
    AsSent,
    // The pick and the commit, where a pick after it would undo what it did.
    EndsInCommit,
    // One pick, where picking an item adds it.
    PicksOnce,
};

// One explorer a workspace offers: what it is called and opened by, what it
// lists, and what choosing in it does.
struct ExplorerRow
{
    std::string Id;
    std::string Title;
    IconId Icon = IconId::None;
    std::vector<KeyChord> Chords = {};
    std::function<ExplorerPage(const ExplorerQuery&)> Explore = {};
    std::function<void(std::string_view key, ExplorerChoice choice, std::size_t mark)> Choose = {};
    ExplorerShape Shape = ExplorerShape::Outline;
    // What it is as of now beyond the above: for Files, the kinds it offers,
    // the one in use and the ones withheld.
    std::function<void(WorkspaceExplorerInfo&)> Describe = {};
    ExplorerDoubleClick DoubleClick = ExplorerDoubleClick::AsSent;
    // It was put away, whatever was chosen in it.
    std::function<void()> Closed = {};
};

// A workspace's explorers as one table: each row's `explorer.<id>` action,
// its entry among the workspace's explorers, and its paging and choosing. A
// workspace adds a row; the shell finds an explorer by its id.
class ExplorerTable
{
public:
    void Offer(ActionCatalog& catalog, ActionContext& context, ExplorerRow row);

    [[nodiscard]] std::vector<WorkspaceExplorerInfo> Infos() const;
    [[nodiscard]] ExplorerPage Explore(const ExplorerQuery& query) const;
    void Choose(std::string_view explorer, std::string_view key, ExplorerChoice choice, std::size_t mark);

    void Closed(std::string_view explorer);

    // The workspace wants `explorer` open, where its action would close one that is.
    void Ask(std::string_view explorer) { Asked = explorer; }
    // The one asked for since this was last called; empty for none.
    [[nodiscard]] std::string TakeAsked() { return std::exchange(Asked, {}); }

    [[nodiscard]] static std::string ActionOf(std::string_view explorer) { return "explorer." + std::string(explorer); }

private:
    [[nodiscard]] const ExplorerRow* Find(std::string_view explorer) const;

    std::vector<ExplorerRow> Rows;
    std::string Asked;
    // The item double clicked, until the click its second press ends in.
    std::string DoubleClicked;
};
