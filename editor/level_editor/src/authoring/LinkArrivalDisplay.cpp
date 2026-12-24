#include "LinkArrivalDisplay.h"

#include "authoring/AffordanceStrokes.h"
#include "document/LinkArrival.h"
#include "document/LinkAuthoring.h"
#include "document/LinkCook.h"
#include "document/WorldDocument.h"
#include "properties/SettingProperties.h"
#include "render/LineShapes.h"

#include <format>
#include <optional>
#include <string>
#include <string_view>

namespace
{
// Metres.
constexpr float kGaze = 0.4f;
constexpr float kDownArrowPastFeet = 0.4f;

struct ArrivalAtEnd
{
    char End;
    LinkArrival Arrival;
};

std::optional<ApertureFrame> FrameOfEnd(WorldDocument& world, ZoneId zone, PersistentEntityId target)
{
    const std::optional<ApertureValue> aperture = ApertureValueOf(FindLinkEnd(world, zone, target));
    if (!aperture || CheckApertureFrame(aperture->Frame, aperture->HalfExtents) != ApertureFrameFault::None)
        return std::nullopt;
    return MakeApertureFrame(aperture->Frame, aperture->HalfExtents);
}

std::vector<ArrivalAtEnd> ArrivalsOf(WorldDocument& world, const WorldLink& link)
{
    if (StateOfLink(link, world.ValidationRecords()) != AuthoredLinkState::Linked)
        return {};
    const std::optional<ApertureFrame> a = FrameOfEnd(world, link.ZoneA, link.EndpointA.Target);
    const std::optional<ApertureFrame> b = FrameOfEnd(world, link.ZoneB, link.EndpointB.Target);
    if (!a || !b)
        return {};
    std::vector<ArrivalAtEnd> arrivals;
    for (const DockSide end : { DockSide::A, DockSide::B })
        if (const auto arrival = ArrivalThrough(link, { *a, *b }, OtherSide(end), kDefaultCharacter))
            arrivals.push_back({ end == DockSide::A ? 'A' : 'B', *arrival });
    return arrivals;
}

void AppendFigure(ViewportAffordanceOutput& output, const LinkArrival& arrival, Vec4 colour)
{
    const Vec3d& centre = arrival.Pose.Position;
    AppendCapsuleEdges(output.Lines, centre, arrival.Pose.Rotation, kDefaultCharacter.Radius,
                       CapsuleHalfSegment(kDefaultCharacter), colour, EditorTheme::OverlayLinePixels);
    const Vec3d face = centre + arrival.Up * CapsuleHalfSegment(kDefaultCharacter)
        + arrival.Pose.Forward() * kDefaultCharacter.Radius;
    AppendLine(output, face, face + arrival.Pose.Forward() * kGaze, colour);
    AppendArrow(output, centre, centre - arrival.Up * (CapsuleHalfHeight(kDefaultCharacter) + kDownArrowPastFeet),
                arrival.Pose.Right(), colour);
}

std::string_view WhatTheyStandOn(const Vec3d& up)
{
    switch (TiltOf(up))
    {
    case FaceTilt::Upright: return "a wall";
    case FaceTilt::FloorOrCeiling: return up.Y > 0.0f ? "the floor" : "the ceiling";
    case FaceTilt::Sloped: break;
    }
    return "a slope";
}
} // namespace

void AppendArrivalFigures(ViewportAffordanceOutput& output, WorldDocument& world, const WorldLink& link, Vec4 colour)
{
    for (const ArrivalAtEnd& at : ArrivalsOf(world, link))
        AppendFigure(output, at.Arrival, colour);
}

std::vector<PropertyNode> ArrivalNotes(WorldDocument& world, const WorldLink& link)
{
    const std::vector<ArrivalAtEnd> arrivals = ArrivalsOf(world, link);
    if (arrivals.empty())
        return {};
    const std::string_view first = WhatTheyStandOn(arrivals.front().Arrival.Up);
    if (first == WhatTheyStandOn(arrivals.back().Arrival.Up))
        return { NoteProperty("arrivals", "Arrivals", std::format("Whoever comes out stands on {}.", first)) };
    std::vector<PropertyNode> notes;
    for (const ArrivalAtEnd& at : arrivals)
        notes.push_back(NoteProperty(std::format("arrivals_{}", at.End), "Arrivals",
                                     std::format("Whoever comes out of end {} stands on {}.", at.End,
                                                 WhatTheyStandOn(at.Arrival.Up))));
    return notes;
}
