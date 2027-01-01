#pragma once

#include <core/metadata/EnumSchema.h>
#include <ecs/ComponentAnnotations.h>
#include <math/Vec.h>
#include <world/identity/PersistableRef.h>
#include <world/serialization/SceneFieldCodec.h>
#include <zone/WorldPartitionIds.h>

#include <array>
#include <cstdint>
#include <string_view>

enum class LinkKind : std::uint32_t
{
    Teleport,
};

template <>
struct EnumSchema<LinkKind>
{
    static constexpr std::array Values = {
        EnumValue{ LinkKind::Teleport, "teleport" },
    };
};

// What a link does to which way is down for who goes through it: docs/zone/links.md, "Crossing upright".
enum class LinkGravity : std::uint32_t
{
    Preserved,
    Carried,
};

template <>
struct EnumSchema<LinkGravity>
{
    static constexpr std::array Values = {
        EnumValue{ LinkGravity::Preserved, "preserved", "World stays down",
                   "A character comes out falling the way it fell before" },
        EnumValue{ LinkGravity::Carried, "carried", "Turns with the doorway",
                   "A character's own down turns as the doorway turns it" },
    };
};

enum DockDirection : std::uint32_t
{
    DockDirectionAToB = 1u << 0,
    DockDirectionBToA = 1u << 1,
    DockDirectionBoth = DockDirectionAToB | DockDirectionBToA,
};

// The identities are the schema names, spaces included: they are display
// labels that became persisted identity, and tidying them now would rename
// every component in every cooked world.
struct SENCHA_COMPONENT("World Dock")
       SENCHA_SCHEMA("World Dock")
       SENCHA_SCENE_CHUNK("WDCK")
WorldDock
{
    SENCHA_FIELD("id")
    DockId Id;

    SENCHA_FIELD("zone_a")
    ZoneId ZoneA;

    SENCHA_FIELD("zone_b")
    ZoneId ZoneB;

    SENCHA_FIELD("half_extents")
    Vec2d HalfExtents{ 1.0f, 1.5f };

    SENCHA_FIELD("directions")
    std::uint32_t Directions = DockDirectionBoth;
};

struct SENCHA_COMPONENT("World Link")
       SENCHA_SCHEMA("World Link")
       SENCHA_SCENE_CHUNK("WLNK")
WorldLink
{
    SENCHA_FIELD("id")
    LinkId Id;

    SENCHA_FIELD("zone_a")
    ZoneId ZoneA;

    SENCHA_FIELD("zone_b")
    ZoneId ZoneB;

    SENCHA_FIELD("kind")
    LinkKind Kind = LinkKind::Teleport;

    SENCHA_FIELD("directions")
    std::uint32_t Directions = DockDirectionBoth;

    // Both set, the link joins two apertures in space; neither, it is a demand
    // edge only; one alone is invalid. docs/zone/links.md.
    SENCHA_FIELD("endpoint_a")
    SENCHA_LABEL("Endpoint A")
    PersistableRef EndpointA{};

    SENCHA_FIELD("endpoint_b")
    SENCHA_LABEL("Endpoint B")
    PersistableRef EndpointB{};

    SENCHA_FIELD("carries_live_light")
    SENCHA_LABEL("Carries Live Light")
    SENCHA_TOOLTIP("Live lights near one end, moving ones included, shine through to the other. Costs frame time "
                   "for each light that reaches the opening. Baked light passes through an authored link whatever "
                   "this says.")
    bool CarriesLiveLight = false;

    SENCHA_FIELD("minimum_exit_rise")
    SENCHA_LABEL("Minimum Rise")
    SENCHA_TOOLTIP("How high, in metres, a character always rises out of an end that lies in a floor, so that one "
                   "walking in slowly can step off onto the edge. One already rising that high keeps its speed. "
                   "Under half the character's height and a few centimetres it may sink back in, and the link "
                   "warns; 0 gives no help.")
    float MinimumExitRise = 1.0f;

    SENCHA_FIELD("gravity")
    SENCHA_LABEL("Gravity on Arrival")
    SENCHA_TOOLTIP("Which way is down for a character that comes out. World stays down: it comes out standing as it "
                   "stood before, and its view rights itself where one end is tilted against the other. Turns with "
                   "the doorway: its own down turns too, so it can walk out onto a wall or a ceiling and see nothing "
                   "tilt. Shots and loose objects that go through turn the same way, and shots it fires there fall "
                   "towards that wall or ceiling. So does what it picks up, drops or throws there. A vehicle turns "
                   "with everyone in it.")
    LinkGravity Gravity = LinkGravity::Preserved;
};

// Whether MinimumExitRise has a use: to someone whose gravity is carried, an exit in a floor is no floor.
[[nodiscard]] constexpr bool HelpsOutOfAFloor(const WorldLink& link) { return link.Gravity != LinkGravity::Carried; }
// In metres, zero where the link gives no help.
[[nodiscard]] constexpr float ExitRiseOf(const WorldLink& link)
{
    return HelpsOutOfAFloor(link) ? link.MinimumExitRise : 0.0f;
}

// One end of a link: the entity's transform is the frame, its forward the front.
struct SENCHA_COMPONENT("sencha.link_aperture")
       SENCHA_SCHEMA("LinkAperture")
       SENCHA_SCENE_CHUNK("LAPT")
       SENCHA_PLACEABLE("Link Aperture")
       SENCHA_PLACE_ICON("plane")
LinkAperture
{
    SENCHA_FIELD("half_extents")
    SENCHA_LABEL("Half Extents")
    SENCHA_TOOLTIP("Half the opening's width and height, in metres. Both ends of a link match.")
    Vec2d HalfExtents{ 1.0f, 2.0f };
};

struct SENCHA_COMPONENT("Dock Gate Binding")
       SENCHA_SCHEMA("Dock Gate Binding")
       SENCHA_SCENE_CHUNK("DGAT")
DockGateBinding
{
    SENCHA_FIELD("dock")
    DockId Id;
};

template <>
struct SceneFieldCodec<ZoneId>
{
    static constexpr bool WrittenFromValue = true;
    static bool Save(IWriteArchive&, std::string_view, ZoneId,
                     SceneSerializationContext&);
    static bool Load(IReadArchive&, std::string_view, ZoneId&,
                     SceneSerializationContext&);
};

template <>
struct SceneFieldCodec<DockId>
{
    static constexpr bool WrittenFromValue = true;
    static bool Save(IWriteArchive&, std::string_view, DockId,
                     SceneSerializationContext&);
    static bool Load(IReadArchive&, std::string_view, DockId&,
                     SceneSerializationContext&);
};

template <>
struct SceneFieldCodec<LinkId>
{
    static constexpr bool WrittenFromValue = true;
    static bool Save(IWriteArchive&, std::string_view, LinkId,
                     SceneSerializationContext&);
    static bool Load(IReadArchive&, std::string_view, LinkId&,
                     SceneSerializationContext&);
};

#if !defined(SENCHA_CODEGEN)
#  include <zone/WorldConnectionComponents.sencha.h>
#endif
