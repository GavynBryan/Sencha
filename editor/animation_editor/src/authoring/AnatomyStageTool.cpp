#include "authoring/AnatomyStageTool.h"

#include "authoring/AnatomyAuthoring.h"
#include "authoring/AnatomyChanges.h"
#include "authoring/AnatomyDrawing.h"
#include "authoring/AnatomyHandles.h"
#include "authoring/AnimationStageMarks.h"

#include "ui/EditorUiStyle.h"

#include <iterator>
#include <memory>
#include <utility>
#include <variant>

namespace
{
constexpr ViewportId kStageView{ 1 };
constexpr float kKnobDp = 4.0f;

// One number of a part dragged: every preview starts from the body as it was.
class PartNumberEdit final : public IValueEditTransaction<float>
{
public:
    PartNumberEdit(AnatomyAuthoring& body, std::size_t part, std::function<void(AnatomyPart&, float)> set)
        : Body(body)
        , Part(part)
        , Set(std::move(set))
    {
    }

    void Preview(const float& value) override { Body.Editing.Preview(ChangedTo(value)); }
    void Commit(const float& value) override { Body.Editing.Commit(ChangedTo(value)); }
    void Cancel() override { Body.Editing.Cancel(); }

private:
    [[nodiscard]] AnatomyData ChangedTo(float value) const
    {
        return ChangePart(Body.Character(), Body.Editing.Before(), Part,
                          [&](AnatomyPart& part) { Set(part, value); }, Body.Sides);
    }

    AnatomyAuthoring& Body;
    std::size_t Part;
    std::function<void(AnatomyPart&, float)> Set;
};
} // namespace

AnatomyStageTool::AnatomyStageTool(AnatomyAuthoring& body)
    : Body(body)
    , Handles([this] { return View ? std::vector<HandleView>{ { kStageView, *View } } : std::vector<HandleView>{}; },
              [this] { return PartHandles(); })
    , Hanging(body)
{
}

std::vector<ValueHandle> AnatomyStageTool::PartHandles()
{
    const std::optional<PosedCharacter> posed = Body.Posed();
    const std::optional<std::size_t> part = Body.PickedPart();
    if (!posed || !part)
        return {};
    return HandlesOfPart(*posed, Body.Reading(), *part, Body.PickedShape(),
                         [this, part = *part](std::function<void(AnatomyPart&, float)> set)
                             -> std::unique_ptr<IValueEditTransaction<float>> {
                             if (!Body.Editing.Begin())
                                 return nullptr;
                             return std::make_unique<PartNumberEdit>(Body, part, std::move(set));
                         });
}

void AnatomyStageTool::Show(const PixelProjection& view, AnimationStageMarks& marks)
{
    View = view;
    Body.Subject.Refresh();
    const std::optional<PosedCharacter> posed = Body.Posed();
    if (!posed)
    {
        (void)Cancel();
        return;
    }
    const AnatomyReading& reading = Body.Reading();
    const std::optional<std::size_t> picked = Body.PickedPart();
    std::optional<AnatomyHit> pointed;
    if (Hanging.Onto())
        pointed = AnatomyHit{ .What = AnatomyHit::Kind::Part, .Index = *Hanging.Onto() };
    else if (Pointer && !Handles.IsChanging() && !Hanging.IsHeld())
        pointed = HitOnBody(*posed, reading, view.RayThroughPixel(*Pointer));
    DrawnBody{ .Posed = *posed, .Reading = reading, .Picked = picked, .PickedShape = Body.PickedShape(),
               .Pointed = pointed }
        .Draw(view, marks);
    if (pointed && Pointer)
        if (const char* offer = WhatAClickDoes(*posed, view.RayThroughPixel(*Pointer), *pointed))
            marks.Labels.push_back({ .At = *Pointer, .Text = offer });
    if (picked)
        if (const std::optional<PlacedJoint> joint = PlaceJoint(*posed, reading, *picked))
            DrawJoint(*joint, reading.Body.Parts[*picked].Joint, view, marks);
    ShowHandles(view, marks);
    Hanging.Show(*posed, view, marks);
}

// Only where the picture does not say it already.
const char* AnatomyStageTool::WhatAClickDoes(const PosedCharacter& posed, const Ray3d& ray, const AnatomyHit& on) const
{
    const AnatomyReading& reading = Body.Reading();
    if (on.What == AnatomyHit::Kind::Flesh)
        return HoldsNoMoreParts(reading.Body) ? "This is all the parts a body can have" : "Click to add a part here";
    const bool again = on.What == AnatomyHit::Kind::Part && Body.PickedPart() == on.Index;
    return again && ShapesUnder(posed, reading, ray, on.Index).size() > 1 ? "Click for the next shape" : nullptr;
}

void AnatomyStageTool::ShowHandles(const PixelProjection& view, AnimationStageMarks& marks)
{
    for (const HandleMarks& handles : Handles.Publish())
    {
        marks.Strokes.insert(marks.Strokes.end(), handles.Strokes.begin(), handles.Strokes.end());
        for (const HandleMarks::Knob& knob : handles.Knobs)
            if (const std::optional<ProjectedPoint> at = view.WorldToPixel(knob.World))
                marks.Dots.push_back({ .Centre = at->Pixel, .Radius = EditorUi::Px(kKnobDp), .Selected = knob.Hot });
        for (const HandleMarks::Readout& readout : handles.Readouts)
            if (const std::optional<ProjectedPoint> at = view.WorldToPixel(readout.World))
                marks.Labels.push_back({ .At = at->Pixel, .Text = readout.Text });
    }
}

void AnatomyStageTool::Hide()
{
    (void)Cancel();
    View.reset();
    Pointer.reset();
}

InputConsumed AnatomyStageTool::OnInput(const InputEvent& event, PointerCapture& capture)
{
    if (const auto* move = std::get_if<PointerMoveEvent>(&event); move != nullptr && View)
        Pointer = View->Region().Contains(move->Position) ? std::optional(move->Position) : std::nullopt;
    if (!Hanging.IsHeld() && Handles.OnInput(event, capture) == InputConsumed::Yes)
        return InputConsumed::Yes;
    return Hanging.OnInput(event, capture);
}

bool AnatomyStageTool::Click(Vec2d at)
{
    const std::optional<PosedCharacter> posed = Body.Posed();
    if (!posed || !View)
        return false;
    const Ray3d ray = View->RayThroughPixel(at);
    if (const std::optional<AnatomyHit> hit = HitOnBody(*posed, Body.Reading(), ray))
        Body.Take(*hit, hit->What == AnatomyHit::Kind::Part ? ShapesUnder(*posed, Body.Reading(), ray, hit->Index)
                                                         : std::vector<std::size_t>{});
    else
        Body.Pick(std::nullopt);
    return true;
}

bool AnatomyStageTool::Cancel()
{
    const bool changing = Handles.IsChanging();
    Handles.Cancel();
    return Hanging.Cancel() || changing;
}
