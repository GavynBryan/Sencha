#include "ToolRegistry.h"

#include "resources/ActiveResources.h"

#include "ToolContext.h"
#include "interaction/InteractionHost.h"

ToolRegistry::ToolRegistry(ToolContext& context)
    : Context(&context)
{
}

void ToolRegistry::Register(std::unique_ptr<ITool> tool)
{
    if (tool == nullptr)
        return;

    Tools.push_back(std::move(tool));
}

bool ToolRegistry::Activate(std::string_view id)
{
    for (std::size_t index = 0; index < Tools.size(); ++index)
    {
        if (Tools[index] != nullptr && Tools[index]->GetId() == id)
            return Activate(index);
    }

    return false;
}

bool ToolRegistry::SelectVariant(std::size_t index, std::size_t variant)
{
    if (index >= Tools.size() || Tools[index] == nullptr || variant >= Tools[index]->GetVariants().size())
        return false;
    if (static_cast<int>(index) != GetActiveIndex())
        (void)Activate(index);
    else
        Tools[index]->CommitPending(*Context);
    Tools[index]->SelectVariant(*Context, variant);
    return true;
}

bool ToolRegistry::Activate(std::size_t index)
{
    if (index >= Tools.size() || Tools[index] == nullptr)
        return false;

    LetGo();
    Borrowed = nullptr;
    ActiveIndex = static_cast<int>(index);
    Tools[ActiveIndex]->OnActivate(*Context);
    return true;
}

void ToolRegistry::LetGo()
{
    if (ITool* active = GetActiveTool())
        active->OnDeactivate(*Context);
    Context->Interactions.Cancel(*Context);
}

void ToolRegistry::Borrow(ITool& tool)
{
    LetGo();
    Borrowed = &tool;
    tool.OnActivate(*Context);
}

void ToolRegistry::PutBack()
{
    if (Borrowed == nullptr)
        return;
    LetGo();
    Borrowed = nullptr;
    if (ITool* active = GetActiveTool())
        active->OnActivate(*Context);
}

ITool* ToolRegistry::GetActiveTool()
{
    return const_cast<ITool*>(static_cast<const ToolRegistry*>(this)->GetActiveTool());
}

const ITool* ToolRegistry::GetActiveTool() const
{
    if (Borrowed != nullptr)
        return Borrowed;
    if (ActiveIndex < 0 || ActiveIndex >= static_cast<int>(Tools.size()))
        return nullptr;

    return Tools[ActiveIndex].get();
}

int ToolRegistry::GetActiveIndex() const
{
    return Borrowed == nullptr ? ActiveIndex : -1;
}

const std::vector<std::unique_ptr<ITool>>& ToolRegistry::GetTools() const
{
    return Tools;
}

void ToolRegistry::Cancel()
{
    if (ITool* active = GetActiveTool())
        active->OnCancel(*Context);
}

InputConsumed ToolRegistry::Click(EditorViewport& viewport, const PointerEvent& pointer)
{
    ITool* active = GetActiveTool();
    if (active == nullptr)
        return InputConsumed::No;

    return active->OnClick(*Context, viewport, pointer);
}

InputConsumed ToolRegistry::DoubleClick(EditorViewport& viewport, const PointerEvent& pointer)
{
    ITool* active = GetActiveTool();
    if (active == nullptr)
        return InputConsumed::No;

    return active->OnDoubleClick(*Context, viewport, pointer);
}

std::unique_ptr<IInteraction> ToolRegistry::BeginDrag(EditorViewport& viewport, const PointerEvent& pressPointer)
{
    ITool* active = GetActiveTool();
    if (active == nullptr)
        return nullptr;

    return active->BeginDrag(*Context, viewport, pressPointer);
}

std::unique_ptr<IInteraction> ToolRegistry::TakeHandedGesture()
{
    ITool* active = GetActiveTool();
    if (active == nullptr)
        return nullptr;

    return active->TakeHandedGesture(*Context);
}

InputConsumed ToolRegistry::Hover(EditorViewport& viewport, Vec2d pos)
{
    ITool* active = GetActiveTool();
    if (active == nullptr)
        return InputConsumed::No;

    return active->OnHover(*Context, viewport, pos);
}

void ToolRegistry::HoverEnd()
{
    if (ITool* active = GetActiveTool())
        active->OnHoverEnd(*Context);
}

InputConsumed ToolRegistry::OnInput(const InputEvent& event)
{
    ITool* active = GetActiveTool();
    if (active == nullptr)
        return InputConsumed::No;

    if (const auto* e = std::get_if<KeyDownEvent>(&event))
        return active->OnKeyDown(*Context, *e);

    return InputConsumed::No;
}

void ToolRegistry::ForwardResourceChanges(ActiveResources& resources)
{
    ResourceWatch = resources.Subscribe([this](AssetType type) {
        if (ITool* tool = GetActiveTool(); tool != nullptr && Context != nullptr)
            tool->OnResourceChanged(*Context, type);
    });
}
