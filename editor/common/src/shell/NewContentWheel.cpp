#include "shell/NewContentWheel.h"

#include "workspaces/WorkspaceHost.h"

#include <utility>

NewContentWheel::NewContentWheel(WorkspaceHost& workspaces, const std::vector<ProjectFile>& project,
                                 std::function<void()> chosen)
    : Workspaces(workspaces)
    , Project(project)
    , Chosen(std::move(chosen))
{
}

const NewContentWheel::Entry* NewContentWheel::At(int index) const
{
    return index >= 0 && index < Count() ? &Entries[static_cast<std::size_t>(index)] : nullptr;
}

IRadialMenuModel::MenuItem NewContentWheel::Item(int index) const
{
    const Entry* entry = At(index);
    return entry != nullptr ? entry->Shown : MenuItem{};
}

std::span<const IRadialMenuModel::MenuItem> NewContentWheel::Variants(int index) const
{
    const Entry* entry = At(index);
    return entry != nullptr ? std::span<const MenuItem>(entry->Variants) : std::span<const MenuItem>{};
}

void NewContentWheel::Select(int index, int variant)
{
    const Entry* entry = At(index);
    if (entry != nullptr && Request(*entry, variant) && Chosen)
        Chosen();
}

bool NewContentWheel::Request(const Entry& entry, int variant)
{
    if (!entry.Action.empty())
        return Workspaces.RequestCreate(entry.Kind, entry.Action);
    return variant >= 0 && static_cast<std::size_t>(variant) < entry.Originals.size()
        && Workspaces.RequestCreateFrom(entry.Kind, entry.Originals[static_cast<std::size_t>(variant)]);
}

void NewContentWheel::Opening(Vec2d)
{
    Entries.clear();
    for (const WorkspaceKind& kind : Workspaces.Kinds())
    {
        if (!Workspaces.IsOffered(kind.Id))
            continue;
        for (const ActionDefinition& action : kind.Creates)
            Entries.push_back({ .Kind = kind.Id, .Shown = { action.Label, action.Icon }, .Action = action.Id });
        for (const ContentDerivation& derivation : kind.CreatesFrom)
        {
            Entry entry{ .Kind = kind.Id, .Shown = { derivation.Label } };
            for (const ProjectFile& file : Project)
                if (file.Abstract && IsOfKind(file, derivation.From))
                {
                    entry.Originals.push_back(file);
                    entry.Names.push_back(file.FilePath.stem().string());
                }
            for (const std::string& name : entry.Names)
                entry.Variants.push_back({ .Label = name });
            if (!entry.Variants.empty())
                Entries.push_back(std::move(entry));
        }
    }
}
