#include "HearingMarks.h"

#include "EditorTheme.h"

#include <gameplay_tags/GameplayTagRegistry.h>
#include <perception/HearingSensor.h>
#include <spatial/acoustic/AcousticQuery.h>
#include <spatial/acoustic/ZoneAcoustics.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace
{
// Decibels from which a turn is worth a label.
constexpr float kWorthSaying = 0.5f;
// Metres at which every sound is taken to be whole, and half as loud at each doubling from there.
constexpr float kWholeWithin = 1.0f;

float FallingOff(float metres)
{
    return kWholeWithin / std::max(metres, kWholeWithin);
}

float InDecibels(float gain)
{
    return 20.0f * std::log10(gain);
}

const char* NameOf(const MarkedPlace& place)
{
    return place.Ear != nullptr ? "character" : "sound";
}

bool IsInside(const AcousticZones& zones, const Vec3d& position)
{
    return std::ranges::any_of(zones.All(), [&](const auto& zone)
                               { return zone.second.Zone.Cells.Lattice.Zone.Contains(position); });
}

std::string WhatACharacterHears(std::span<const AcousticArrival> arrivals, const HearingSensor& ear)
{
    if (ear.Sensitivity <= 0.0f)
        return "This character hears nothing: its sensitivity is 0";
    return std::format("This character hears a sound made at the listener if it carries {:.1f} m or more",
                       SeemsAsFarAs(arrivals) / ear.Sensitivity);
}

class HearingWriter
{
public:
    HearingWriter(const AcousticQuery& query, const MarkedPlace& place, const GameplayTagRegistry& surfaces,
                  const AcousticMaterials& materials)
        : Query(query)
        , Here(query.Walked().Position())
        , Sound(place.Position)
        , SoundName(NameOf(place))
        , Surfaces(surfaces)
        , Materials(materials)
        , EdgeDecibels(query.Walked().WalkedZones().Volumes.DecibelsBetween(Here, Sound))
    {
    }

    void Write(std::span<const AcousticArrival> arrivals)
    {
        for (const AcousticArrival& arrival : arrivals)
            if (arrival.Kind == AcousticArrivalKind::Around)
                WriteWayRound(arrival.Route);
            else
                WriteStraightLine();
        if (std::abs(EdgeDecibels) >= kWorthSaying)
            Label(Vec3d::Lerp(Here, Sound, 0.25f), EditorTheme::AcousticNearlyShut,
                  EdgeDecibels > 0.0f
                      ? std::format("acoustic edges take: \xE2\x88\x92{:.0f} dB", EdgeDecibels)
                      : std::format("acoustic edges give back up to {:.0f} dB", -EdgeDecibels));
        Label(Sound, EditorTheme::DimensionLabel, Summary(arrivals));
    }

    HearingMarks Marks;

private:
    void WriteStraightLine()
    {
        const Vec3d along = (Sound - Here).Normalized();
        float clearFrom = 0.0f;
        for (const SolidSpan& solid : Query.Solids())
        {
            const Vec3d enters = Here + along * solid.Enter;
            const Vec3d leaves = Here + along * solid.Leave;
            Line(Here + along * clearFrom, enters, EditorTheme::AcousticNode);
            Line(enters, leaves, EditorTheme::AcousticNearlyShut);
            clearFrom = solid.Leave;
            const std::string_view surface = Surfaces.GetName(solid.Surface);
            Label((enters + leaves) * 0.5f, EditorTheme::AcousticNearlyShut,
                  std::format("{:.2f} m of {}: \xE2\x88\x92{:.0f} dB", solid.Leave - solid.Enter,
                              surface.empty() ? "solid" : surface, SolidLossDecibels({ &solid, 1 }, Materials)));
        }
        Line(Here + along * clearFrom, Sound, EditorTheme::AcousticNode);
    }

    void WriteWayRound(const AcousticRoute& route)
    {
        Vec3d from = Here;
        AcousticLoss byTurns;
        for (const AcousticTurn& turn : Query.Walked().TurnsOf(route))
        {
            byTurns = byTurns + turn.Loss;
            Line(from, turn.Position, EditorTheme::AcousticOpen);
            from = turn.ContinuesFrom;
            if (turn.LinkExitNormal)
                Label(turn.ContinuesFrom, EditorTheme::AcousticOpen, "comes through a world link");
            if (turn.Loss.Decibels >= kWorthSaying)
                Label(turn.Position, EditorTheme::AcousticOpen,
                      std::format("turns in {:.1f} m\xC2\xB2: \xE2\x88\x92{:.0f} dB", turn.Area, turn.Loss.Decibels));
        }
        if (route.TurnCount > 0)
            Line(from, Sound, EditorTheme::AcousticOpen);
        const float behind = route.Loss.Decibels - byTurns.Decibels - EdgeDecibels;
        if (!route.PassesLink && route.Loss.Decibels > 0.0f && behind >= kWorthSaying)
            Label(Vec3d::Lerp(from, Sound, 0.75f), EditorTheme::AcousticOpen,
                  std::format("for being behind it: \xE2\x88\x92{:.0f} dB", behind));
    }

    [[nodiscard]] std::string Summary(std::span<const AcousticArrival> arrivals) const
    {
        const AcousticRoute& nearest = NearestRoute(arrivals);
        const float metres = nearest.Metres;
        const bool isNearerByLink = nearest.PassesLink;
        if (!isNearerByLink && arrivals.front().Route.Loss == AcousticLoss{})
            return std::format("Heard clearly, {:.1f} m", metres);
        const AcousticMix mix = MixArrivals(arrivals, Here, FallingOff);
        std::string text = std::format("{:.0f} dB quieter than in the clear, highs {:.0f} dB",
                                       InDecibels(FallingOff(metres) / mix.Gain),
                                       InDecibels(FallingOff(metres) / mix.HighGain));
        if (isNearerByLink)
            text += std::format(", {:.1f} m off by a world link", metres);
        if (arrivals.size() == 1 && arrivals.front().Kind == AcousticArrivalKind::Through)
            text += ". " + WhyNoWayRound();
        return text;
    }

    [[nodiscard]] std::string WhyNoWayRound() const
    {
        const AcousticWalk& walk = Query.Walked();
        if (walk.Places().empty())
            return "The listener is inside something solid";
        std::vector<AcousticPlace> places;
        walk.FindPlaces(Sound, places);
        if (places.empty())
            return std::format("The {} is inside something solid", SoundName);
        switch (walk.Reached())
        {
        case AcousticWalk::Reach::MostMetres:
            return std::format("No way round within {:.0f} m", AcousticWalk::kMostMetres);
        case AcousticWalk::Reach::MostNodes:
            return std::format("No way round within {} rooms", AcousticWalk::kMostNodes);
        case AcousticWalk::Reach::Everywhere:
            break;
        }
        return "No way round";
    }

    void Line(const Vec3d& from, const Vec3d& to, const Vec4& color)
    {
        Marks.Lines.push_back({ .From = from, .To = to, .Color = color, .Thickness = EditorTheme::OverlayLinePixels * 2.0f });
    }

    void Label(const Vec3d& at, const Vec4& color, std::string text)
    {
        Marks.Labels.push_back({ .World = at, .Color = color, .Text = std::move(text) });
    }

    const AcousticQuery& Query;
    Vec3d Here;
    Vec3d Sound;
    const char* SoundName;
    const GameplayTagRegistry& Surfaces;
    const AcousticMaterials& Materials;
    float EdgeDecibels;
};
} // namespace

HearingMarks MarkHearing(AcousticQuery& query, const MarkedPlace& place, const GameplayTagRegistry& surfaces,
                         const AcousticMaterials& materials)
{
    const AcousticWalk& walk = query.Walked();
    for (const auto& [position, name] : { std::pair(walk.Position(), "listener"), std::pair(place.Position, NameOf(place)) })
        if (!IsInside(walk.WalkedZones(), position))
            return { .Lines = {},
                     .Labels = { { .World = place.Position,
                                   .Color = EditorTheme::ProblemWarning,
                                   .Text = std::format("Cannot say: the {} is outside the open level or zone", name) } } };
    const std::span<const AcousticArrival> arrivals = query.Ask(place.Position, materials);
    HearingWriter writer(query, place, surfaces, materials);
    writer.Write(arrivals);
    if (place.Ear != nullptr)
        writer.Marks.Labels.back().Text += ". " + WhatACharacterHears(arrivals, *place.Ear);
    return std::move(writer.Marks);
}
