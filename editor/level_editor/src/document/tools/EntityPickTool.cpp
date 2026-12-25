#include "document/tools/EntityPickTool.h"

#include "document/EditorScene.h"
#include "document/EntityLabel.h"
#include "overlay/EditorOverlayState.h"
#include "selection/SelectionService.h"
#include "tools/ToolContext.h"
#include "viewport/Picking.h"

#include <SDL3/SDL_keycode.h>

#include <format>
#include <utility>

std::string EntityPickTool::Hint(const ToolContext& ctx) const
{
    if (IsStale(ctx))
        return {};
    const std::string wanted = std::format("Click the entity for {}, or press Escape", Pick.For);
    return Refused.empty() ? wanted : std::format("{} can't go there. {}", Refused, wanted);
}

void EntityPickTool::OnActivate(ToolContext& ctx)
{
    AskedAtSelection = ctx.Selection.Revision();
    Refused.clear();
}

void EntityPickTool::OnDeactivate(ToolContext& ctx)
{
    ctx.Overlay.Hover = {};
    Pick = {};
}

bool EntityPickTool::IsStale(const ToolContext& ctx) const { return ctx.Selection.Revision() != AskedAtSelection; }

EntityId EntityPickTool::AdmittedAt(ToolContext& ctx, EditorViewport& viewport, Vec2d pos) const
{
    EntityId entity = ctx.Picking.Pick(viewport, pos, ctx.Scene).Entity;
    while (entity.IsValid() && !Pick.Admits(entity))
        entity = ctx.Scene.GetParent(entity);
    return entity;
}

InputConsumed EntityPickTool::OnHover(ToolContext& ctx, EditorViewport& viewport, Vec2d pos)
{
    if (IsStale(ctx))
    {
        ctx.PutToolBack();
        return InputConsumed::No;
    }
    const EntityId admitted = AdmittedAt(ctx, viewport, pos);
    ctx.Overlay.Hover = {};
    if (admitted.IsValid())
        ctx.Overlay.Hover.Element = SelectableRef::EntitySelection(ctx.Scene.GetRegistry().Id, admitted);
    return InputConsumed::Yes;
}

InputConsumed EntityPickTool::OnClick(ToolContext& ctx, EditorViewport& viewport, const PointerEvent& pointer)
{
    if (IsStale(ctx))
    {
        ctx.PutToolBack();
        return InputConsumed::Yes;
    }
    const EntityId admitted = AdmittedAt(ctx, viewport, pointer.Position);
    if (!admitted.IsValid())
    {
        const EntityId under = ctx.Picking.Pick(viewport, pointer.Position, ctx.Scene).Entity;
        Refused = under.IsValid() ? EntityLabel(ctx.Document, under) : std::string{};
        return InputConsumed::Yes;
    }
    // Put back first: taking the entity may rebuild what the tool works on.
    const auto take = std::move(Pick.Take);
    ctx.PutToolBack();
    take(admitted);
    return InputConsumed::Yes;
}

InputConsumed EntityPickTool::OnKeyDown(ToolContext& ctx, const KeyDownEvent& event)
{
    if (event.Key != SDLK_ESCAPE)
        return InputConsumed::No;
    ctx.PutToolBack();
    return InputConsumed::Yes;
}
