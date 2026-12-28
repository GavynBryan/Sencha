#include "authoring/AnatomyStageTool.h"

#include "authoring/AnatomyActs.h"
#include "authoring/AnatomyAuthoring.h"
#include "authoring/AnatomyChanges.h"
#include "authoring/AnatomyDrawing.h"
#include "authoring/AnatomyHandles.h"
#include "authoring/AnatomyJointDrawing.h"
#include "authoring/AnatomyNames.h"
#include "authoring/AnatomyRoom.h"
#include "authoring/AnimationStageMarks.h"

#include "ui/EditorUiStyle.h"

#include <format>
#include <iterator>
#include <memory>
#include <span>
#include <string>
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

    void Preview(const float& value) override { Body.PreviewPart(Part, SettingTo(value)); }
    void Commit(const float& value) override { Body.CommitPart(Part, SettingTo(value)); }
    void Cancel() override { Body.Editing.Cancel(); }

private:
    [[nodiscard]] AnatomyPartChange SettingTo(float value) const
    {
        return [this, value](AnatomyPart& part) { Set(part, value); };
    }

    AnatomyAuthoring& Body;
    std::size_t Part;
    std::function<void(AnatomyPart&, float)> Set;
};

std::vector<std::string> NamesOf(const AnatomyData& body, std::span<const std::size_t> parts)
{
    std::vector<std::string> names;
    for (const std::size_t part : parts)
        names.push_back(body.Parts[part].Name);
    return names;
}

// `bone` has no part, or is to have one across from it only.
std::string OfferText(const AnatomyKeeping& keeping, const AnatomyData& before, const std::string& bone, bool ghost)
{
    if (!keeping.HasRoom)
        return WhyNoRoomForParts(before, keeping.Added());
    const bool one = keeping.Asked.size() == 1;
    const std::string asked = SpokenPartNames(NamesOf(keeping.Body, keeping.Asked));
    std::string text = ghost                      ? "Keep the " + asked
                     : PartOnBone(before, bone)   ? std::format("Click to add the {}, across from this one", asked)
                     : one                        ? "Click to add a part here"
                                                  : "Click to add a part here and one across from it";
    if (!keeping.Joining.empty())
        text += one ? ", and what joins it to the rest" : ", and what joins them";
    return text;
}

std::vector<std::size_t> GhostsAmong(const AnatomyKeeping& keeping, const AnatomyReading& reading,
                                     const AnatomyCharacter& character)
{
    std::vector<std::size_t> ghosts;
    for (const std::size_t ghost : reading.Ghosts)
        if (PartOnBone(keeping.Body, character.Skeleton.Joints[reading.Guess.Parts[ghost].Bone].Name))
            ghosts.push_back(ghost);
    return ghosts;
}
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
    if (!posed || !part || !View)
        return {};
    return HandlesOfPart(*posed, Body.Reading(), *part, Body.PickedShape(), *View,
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
    // Asked first: what a pointed knob changes is shown, and nothing under it is lit or offered.
    const std::vector<HandleMarks> handles = Handles.Publish();
    ShowBody(*posed, view, marks);
    if (const std::optional<std::size_t> picked = Body.PickedPart())
        ShowJoint(*posed, *picked, view, marks);
    const bool onJoint = JointKnobOfKey(Handles.PointedKey()).has_value();
    ShowHandles(handles, onJoint, view, marks);
    if (!onJoint)
        Hanging.Show(*posed, view, marks);
}

std::optional<AnatomyHit> AnatomyStageTool::PointedAt(const PosedCharacter& posed, const PixelProjection& view)
{
    if (Hanging.Onto())
        return AnatomyHit{ .What = AnatomyHit::Kind::Part, .Index = *Hanging.Onto() };
    if (!Pointer || !Handles.PointedKey().empty() || Handles.IsChanging() || Hanging.IsHeld())
        return std::nullopt;
    return Body.HitUnder(posed, view.RayThroughPixel(*Pointer));
}

void AnatomyStageTool::ShowBody(const PosedCharacter& posed, const PixelProjection& view, AnimationStageMarks& marks)
{
    const std::optional<AnatomyHit> pointed = PointedAt(posed, view);
    const AnatomyKeeping* offer = pointed ? Body.OfferAt(*pointed) : nullptr;
    const std::optional<std::size_t> picked = Body.PickedPart();
    DrawnBody{ .Posed = posed, .Reading = Body.Reading(), .Picked = picked,
               .PickedShape = Body.PickedShape(), .Pointed = pointed,
               .Offered = offer != nullptr && offer->HasRoom ? GhostsAmong(*offer, Body.Reading(), Body.Character())
                                                             : std::vector<std::size_t>{},
               .Across = picked ? PartDoneWith(Body.Character(), Body.Reading().Body, *picked, Body.Sides)
                                : std::nullopt,
               // So that the part and where it would stop are all there is to see.
               .Alone = JointKnobOfKey(Handles.PointedKey()).has_value() }
        .Draw(view, marks);
    if (pointed && Pointer)
        ShowOffer(posed, view, *pointed, marks);
}

void AnatomyStageTool::ShowOffer(const PosedCharacter& posed, const PixelProjection& view, const AnatomyHit& on,
                                 AnimationStageMarks& marks)
{
    const AnatomyReading& reading = Body.Reading();
    if (const AnatomyKeeping* offer = Body.OfferAt(on))
        marks.Labels.push_back({ .At = *Pointer,
                                 .Text = OfferText(*offer, reading.Body, Body.Character().Skeleton.Joints[Body.BoneAt(on)].Name,
                                                   on.What == AnatomyHit::Kind::Guess),
                                 .Warns = !offer->HasRoom });
    else if (Body.PickedPart() == on.Index
             && ShapesUnder(posed, reading, view.RayThroughPixel(*Pointer), on.Index).size() > 1)
        marks.Labels.push_back({ .At = *Pointer, .Text = "Click for the next shape" });
}

void AnatomyStageTool::ShowJoint(const PosedCharacter& posed, std::size_t part, const PixelProjection& view,
                                 AnimationStageMarks& marks)
{
    const std::optional<PlacedJoint> joint = PlaceJoint(posed, Body.Reading(), part);
    if (!joint)
        return;
    const AnatomyReading& reading = Body.Reading();
    const AnatomyPart& at = reading.Body.Parts[part];
    const std::vector<NamedStrokes> named =
        DrawJoint({ .Joint = *joint, .Part = at, .Used = reading.Used[part], .Moments = Body.Character().Moments,
                    .Leans = LeanNamesOf(Body.Character().Bound[*reading.Bones[part]].Rotation, at.Joint),
                    .Pointed = JointKnobOfKey(Handles.PointedKey()) },
                  view, marks);
    // A pointed knob says what it does, and that is enough.
    if (!Pointer || !Handles.PointedKey().empty() || Hanging.IsHeld())
        return;
    if (const NamedStrokes* under = StrokesUnder(named, view, marks, *Pointer))
        marks.Labels.push_back({ .At = *Pointer, .Text = under->Says, .Warns = under->Warns });
}

void AnatomyStageTool::ShowHandles(std::span<const HandleMarks> handles, bool hotAlone, const PixelProjection& view,
                                   AnimationStageMarks& marks)
{
    for (const HandleMarks& shown : handles)
    {
        if (!hotAlone)
            marks.Strokes.insert(marks.Strokes.end(), shown.Strokes.begin(), shown.Strokes.end());
        for (const HandleMarks::Knob& knob : shown.Knobs)
            if (const std::optional<ProjectedPoint> at = view.WorldToPixel(knob.World); at && (knob.Hot || !hotAlone))
                marks.Dots.push_back({ .Centre = at->Pixel, .Radius = EditorUi::Px(kKnobDp), .Selected = knob.Hot,
                                       .OfAngle = knob.OfAngle });
        for (const HandleMarks::Readout& readout : shown.Readouts)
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

void AnatomyStageTool::PointerLeft()
{
    Pointer.reset();
    Handles.PointerLeft();
    Hanging.PointerLeft();
}

bool AnatomyStageTool::Click(Vec2d at)
{
    const std::optional<PosedCharacter> posed = Body.Posed();
    if (!posed || !View)
        return false;
    const Ray3d ray = View->RayThroughPixel(at);
    if (const std::optional<AnatomyHit> hit = Body.HitUnder(*posed, ray))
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
