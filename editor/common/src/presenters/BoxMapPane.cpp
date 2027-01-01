#include "presenters/BoxMapPane.h"

#include "input/SdlEventTranslation.h"
#include "presenters/MapSurface.h"
#include "ui/EditorUiStyle.h"
#include "workspaces/WorkspaceWindow.h"

#include <app/GameContexts.h>
#include <ui/UiService.h>

#include <utility>

BoxMapPane::BoxMapPane(UiService* ui)
{
    if (ui != nullptr && ui->IsReady())
        Surface = std::make_unique<MapSurface>(*ui);
}

BoxMapPane::~BoxMapPane() = default;

void BoxMapPane::MoveTo(const WorkspaceWindow& window)
{
    if (Surface != nullptr)
        Surface->MoveTo(window.Content);
}

void BoxMapPane::Hide()
{
    if (Surface != nullptr)
        Surface->Present(std::nullopt);
}

void BoxMapPane::Show(const Subject& subject, const std::function<BoxMap()>& map,
                      const std::function<std::string()>& emptyNote)
{
    if (Surface == nullptr)
        return;
    if (!Ground.All.IsValid() || Ground.All.Area() <= 0.0f)
    {
        Hide();
        return;
    }
    const float scale = EditorUi::UiScale;
    const bool elsewhere = !Last || Last->Of.Place != subject.Place;
    if (elsewhere || Last->Of != subject || Last->Ground != Ground || Last->Scale != scale)
    {
        if (elsewhere)
            Canvas.Cancel();
        BoxMap shown = map();
        Last = Shown{ .Of = subject, .Ground = Ground, .Scale = scale, .IsEmpty = shown.Boxes.empty() };
        Canvas.Show(std::move(shown), Ground, scale);
        if (elsewhere)
            Canvas.FrameAll();
    }
    if (const std::string key = std::exchange(Revealing, {}); !key.empty())
        Canvas.BringIntoView(key);
    MapDrawing drawing = Canvas.Draw();
    if (Last->IsEmpty)
        drawing.Note = emptyNote();
    Surface->Present(drawing);
}

MapAsk BoxMapPane::OnPlatformEvent(PlatformEventContext& ctx)
{
    const std::optional<InputEvent> event = TranslateSdlEvent(ctx.Event);
    if (!event || (ctx.Handled && !Canvas.IsHeld()))
        return {};
    BoxMapPointer::Took took = Canvas.OnInput(*event);
    if (took.Consumed == InputConsumed::Yes)
        ctx.Handled = true;
    return std::move(took.Asked);
}
