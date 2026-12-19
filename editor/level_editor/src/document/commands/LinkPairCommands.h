#pragma once

#include "commands/ICommand.h"
#include "document/LinkAuthoring.h"

#include <core/identity/Id.h>
#include <math/Vec.h>
#include <math/geometry/3d/Transform3d.h>
#include <zone/WorldConnectionComponents.h>
#include <zone/ZoneId.h>

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

class EditorDocument;
class SelectionService;
class WorldDocument;

// The edits that keep a link and its two apertures in step across the
// documents that hold them, each one undo step. They find their entities by
// persistent id when they run, so a step still lands after another step's undo
// has restored those entities under new handles. docs/zone/links.md, "Authoring".

struct LinkApertureSite
{
    ZoneId Zone;
    Transform3f Frame;
    Vec2d HalfExtents;
};

struct PlacedLink
{
    std::unique_ptr<ICommand> Command;
    PersistentEntityId Link;
    PersistentEntityId ApertureA;
    PersistentEntityId ApertureB;
};

// An aperture at each site and the link joining them in the link host, end A
// at `a`. `settings` gives all of the link but its id, its zones and its ends.
// Given a selection, what is placed in the focused document is selected: the
// link with the world scene focused, an aperture with its zone focused. No
// command when a site's zone is not open.
[[nodiscard]] PlacedLink MakePlaceLinkCommand(WorldDocument& world, const LinkApertureSite& a,
                                              const LinkApertureSite& b, const WorldLink& settings,
                                              SelectionService* selection);

struct ZoneLinkFace
{
    ZoneId Zone;
    LinkFace Face;
};

// A link between two brush faces, an aperture fitted to each (FitLinkToFaces).
[[nodiscard]] PlacedLink MakeLinkBetweenFaces(WorldDocument& world, const ZoneLinkFace& a, const ZoneLinkFace& b,
                                              const WorldLink& settings, SelectionService* selection);

[[nodiscard]] std::unique_ptr<ICommand> MakeSetWorldLinkCommand(WorldDocument& world, PersistentEntityId link,
                                                                WorldLink before, WorldLink after);

struct ApertureValue
{
    Transform3f Frame;
    Vec2d HalfExtents;
};

struct ApertureEdit
{
    EditorDocument* Document = nullptr;
    PersistentEntityId Aperture;
    ApertureValue Before;
    ApertureValue After;
};

// `aperture` and, when exactly one link names it, the aperture at its other
// end, each edit's before and after both as they stand. A closed zone holding
// the other end is opened.
[[nodiscard]] std::vector<ApertureEdit> LinkedApertures(WorldDocument& world, EditorDocument& document,
                                                        PersistentEntityId aperture);
// Sizes `edits` from LinkedApertures to `halfExtents`, moving the first one's
// centre by `offset` in its own right/up basis and the other end's to match.
void ResizeLinkedApertures(std::span<ApertureEdit> edits, Vec2d offset, Vec2d halfExtents);
// Writes each edit's after, or its before, without marking anything edited:
// what a preview shows.
void ApplyApertureEdits(std::span<const ApertureEdit> edits, bool after);
[[nodiscard]] std::unique_ptr<ICommand> MakeSetAperturesCommand(std::vector<ApertureEdit> edits);

// `aperture` a quarter turn round about its normal, clockwise seen from in
// front. The other end stays, so what crosses comes out turned by as much. Null
// when `document` holds no such aperture.
[[nodiscard]] std::unique_ptr<ICommand> MakeQuarterTurnApertureCommand(EditorDocument& document,
                                                                       PersistentEntityId aperture);

// The link and both its apertures copied under fresh identities and a fresh
// link id. The copy in the focused document is selected: the link's when the
// world scene is focused. Null unless both apertures can be found; a closed
// zone holding one is opened.
[[nodiscard]] std::unique_ptr<ICommand> MakeDuplicateLinkPairCommand(WorldDocument& world, PersistentEntityId link,
                                                                     SelectionService& selection);

// The link and whichever of its apertures can be found, removed together.
[[nodiscard]] std::unique_ptr<ICommand> MakeDeleteLinkPairCommand(WorldDocument& world, PersistentEntityId link,
                                                                  SelectionService& selection);

// Every link naming one of `moved` takes `target` as that end's zone, for
// apertures moving between zones. Null when no link names one.
[[nodiscard]] std::unique_ptr<ICommand> MakeLinkZonesFollowCommand(WorldDocument& world,
                                                                   std::span<const PersistentEntityId> moved,
                                                                   ZoneId target);
