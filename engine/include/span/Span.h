#pragma once

#include <ecs/ComponentAnnotations.h>
#include <ecs/EntityId.h>
#include <math/Vec.h>

#include <cstdint>
#include <optional>
#include <type_traits>

class World;

// See docs/gameplay/spans.md.

// What one end of a span is fixed to.
enum class SpanAnchor : std::uint8_t
{
    // Not set: the span is hidden.
    None,
    // A point in the world.
    Point,
    // A point on an entity, as it is drawn.
    Entity,
    // A point in an entity's aim, as it is drawn.
    Aim,
};

struct SpanEnd
{
    SpanAnchor Anchor = SpanAnchor::None;
    EntityId Entity{};
    // Point: where, in the world. Entity: where, in the entity's own frame.
    // Aim: metres right, up and forward of the entity's aim origin.
    Vec3d Offset = Vec3d::Zero();
};

// A mesh stretched between two ends each frame, drawn where the ends are drawn
// that same frame. +Z runs along the span.
struct SENCHA_COMPONENT("sencha.span")
       SENCHA_SCHEMA("Span")
       SENCHA_SCENE_CHUNK("SPAN")
Span
{
    SENCHA_FIELD("mesh_length")
    SENCHA_LABEL("Mesh length")
    SENCHA_TOOLTIP("Metres the mesh spans along its +Z, centred on its origin.")
    float MeshLength = 1.0f;
};

// Where a span runs, set by whatever owns its entity. A span whose end is not
// set or is fixed to an entity that is gone is hidden; one that passes a link
// aperture stops there. A span never ends its entity; its owner does.
struct SENCHA_COMPONENT("sencha.span_ends") SpanEnds
{
    SpanEnd From;
    SpanEnd To;
};

static_assert(std::is_trivially_copyable_v<Span>);
static_assert(std::is_trivially_copyable_v<SpanEnds>);

// Shorter than this, a span is hidden.
inline constexpr float kShortestSpan = 0.05f;

// Where `end` is drawn at `presentationAlpha`, in the world; nothing when it is
// not set or is fixed to an entity that is gone.
[[nodiscard]] std::optional<Vec3d> DrawnSpanEnd(const World& world, const SpanEnd& end, double presentationAlpha);

// Where a span from `from` towards `to` is drawn to: `to`, or the first link
// aperture it passes from the front, since a span is straight and the far side
// of a link is elsewhere.
[[nodiscard]] Vec3d SpanReachBeforeLinks(const World& world, const Vec3d& from, const Vec3d& to);

// Once per frame, before presentation propagation and after attachments are
// placed: stretches each span between where its ends are drawn at
// `presentationAlpha`.
void PlaceSpans(World& world, double presentationAlpha);

#if !defined(SENCHA_CODEGEN)
#  include <span/Span.sencha.h>
#endif
