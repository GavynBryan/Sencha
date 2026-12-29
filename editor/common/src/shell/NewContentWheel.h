#pragma once

#include "tools/RadialMenuModel.h"

#include "actions/ActionCatalog.h"
#include "project/ProjectFiles.h"

#include <functional>
#include <string>
#include <vector>

class WorkspaceHost;

// What can be made new, as a wheel: every offered workspace kind's create
// actions, and what it makes from a file there is only to be built on, each
// such file of `project` a variant. Choosing one has the host perform it in
// that kind's workspace, and `chosen` is told.
class NewContentWheel final : public IRadialMenuModel
{
public:
    // `project` outlives the wheel.
    NewContentWheel(WorkspaceHost& workspaces, const std::vector<ProjectFile>& project, std::function<void()> chosen);

    [[nodiscard]] int Count() const override { return static_cast<int>(Entries.size()); }
    [[nodiscard]] MenuItem Item(int index) const override;
    [[nodiscard]] int ActiveIndex() const override { return -1; }
    [[nodiscard]] std::span<const MenuItem> Variants(int index) const override;
    void Select(int index, int variant) override;
    void Opening(Vec2d pointer) override;

private:
    struct Entry
    {
        std::string Kind;
        MenuItem Shown;
        // Empty when it is made from one of the originals.
        std::string Action = {};
        std::vector<ProjectFile> Originals = {};
        std::vector<std::string> Names = {}; // what Variants show; they hold views of these
        std::vector<MenuItem> Variants = {};
    };

    [[nodiscard]] const Entry* At(int index) const;
    [[nodiscard]] bool Request(const Entry& entry, int variant);

    WorkspaceHost& Workspaces;
    const std::vector<ProjectFile>& Project;
    std::function<void()> Chosen;
    std::vector<Entry> Entries;
};
