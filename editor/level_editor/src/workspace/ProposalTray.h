#pragma once

#include "workspaces/ExplorerTable.h"

#include <filesystem>
#include <string>
#include <string_view>

class ActionCatalog;
class ActionContext;
class EditorOperations;
class LevelTarget;
class NoticeQueue;
struct LevelDraft;

// The proposals before the designer: the open drafts, each with what it would
// change, and the proposal files in
// the project's .proposals folder not yet opened. Picking a draft shows it over
// the level; picking a file opens it. Accept and reject act on the draft shown,
// through the same draft operations an agent or the console uses.
class ProposalTray
{
public:
    static constexpr std::string_view kId = "proposals";

    // `proposals` is <project>/.proposals; empty without a project.
    ProposalTray(LevelTarget& level, EditorOperations& operations, NoticeQueue& notices,
                 std::filesystem::path proposals);

    [[nodiscard]] ExplorerRow Row();
    // proposal.accept and proposal.reject.
    void Offer(ActionCatalog& catalog, ActionContext& context);

private:
    ExplorerPage Explore(const ExplorerQuery& query);
    void Choose(std::string_view key, ExplorerChoice choice);
    // Runs a draft operation on the shown draft and says how it went.
    void Settle(std::string_view operation, std::string_view done);
    std::string Summary(const LevelDraft& draft);

    LevelTarget& Level;
    EditorOperations& Operations;
    NoticeQueue& Notices;
    std::filesystem::path Proposals;
};
