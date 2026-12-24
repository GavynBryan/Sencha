#include "LinkArrivalDisplay.h"

#include "authoring/AffordanceStrokes.h"
#include "document/LinkArrival.h"
#include "document/LinkAuthoring.h"
#include "document/LinkCook.h"
#include "document/WorldDocument.h"
#include "properties/SettingProperties.h"
#include "render/LineShapes.h"

#include <cassert>
#include <format>
#include <optional>

namespace
{
// Metres.
constexpr float kGazeLength = 0.4f;
constexpr float kDownArrowLengthPastFeet = 0.4f;

struct ArrivalAtEnd
{
    DockSide End;
    ExpectedArrival Arrival;
};

std::vector<ArrivalAtEnd> ArrivalsOf(WorldDocument& world, const WorldLink& link)
{
    if (StateOfLink(link, world.ValidationRecords()) != AuthoredLinkState::Linked)
        return {};
    const std::optional<ApertureFrame> a = ApertureFrameOf(FindLinkEnd(world, link.ZoneA, link.EndpointA.Target));
    const std::optional<ApertureFrame> b = ApertureFrameOf(FindLinkEnd(world, link.ZoneB, link.EndpointB.Target));
    if (!a || !b)
        return {};
    std::vector<ArrivalAtEnd> arrivals;
    for (const DockSide end : { DockSide::A, DockSide::B })
        if (const auto arrival = ExpectedArrivalAt(link, { *a, *b }, end, kDefaultCharacter))
            arrivals.push_back({ end, *arrival });
    return arrivals;
}

void AppendFigure(ViewportAffordanceOutput& output, const Transform3f& stands, Vec4 colour)
{
    const Vec3d& centre = stands.Position;
    AppendCapsuleEdges(output.Lines, centre, stands.Rotation, kDefaultCharacter.Radius,
                       CapsuleHalfSegment(kDefaultCharacter), colour, EditorTheme::OverlayLinePixels);
    const Vec3d face = centre + stands.Up() * CapsuleHalfSegment(kDefaultCharacter)
        + stands.Forward() * kDefaultCharacter.Radius;
    AppendLine(output, face, face + stands.Forward() * kGazeLength, colour);
    AppendArrow(output, centre,
                centre - stands.Up() * (CapsuleHalfHeight(kDefaultCharacter) + kDownArrowLengthPastFeet),
                stands.Right(), colour);
}
} // namespace

void AppendArrivalFigures(ViewportAffordanceOutput& output, WorldDocument& world, const WorldLink& link, Vec4 colour)
{
    for (const ArrivalAtEnd& at : ArrivalsOf(world, link))
        AppendFigure(output, at.Arrival.Pose, colour);
}

std::vector<PropertyNode> ArrivalNotes(WorldDocument& world, const WorldLink& link)
{
    const std::vector<ArrivalAtEnd> arrivals = ArrivalsOf(world, link);
    assert(arrivals.size() <= 2 && "a link has two ends");
    if (arrivals.empty())
        return {};
    const StandsOn ground = arrivals.front().Arrival.Ground;
    if (ground == arrivals.back().Arrival.Ground)
        return { NoteProperty("arrivals", "Arrivals",
                              std::format("Whoever comes out stands on {}.", WordsForGround(ground))) };
    std::vector<PropertyNode> notes;
    for (const ArrivalAtEnd& at : arrivals)
        notes.push_back(NoteProperty(std::format("arrivals_{}", LetterOfLinkEnd(at.End)), "Arrivals",
                                     std::format("Whoever comes out of end {} stands on {}.", LetterOfLinkEnd(at.End),
                                                 WordsForGround(at.Arrival.Ground))));
    return notes;
}
