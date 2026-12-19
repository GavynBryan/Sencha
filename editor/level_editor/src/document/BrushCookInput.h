#pragma once

#include "brush/BrushCleanup.h"
#include "brush/BrushEvaluation.h"
#include "brush/BrushTessellation.h"
#include "document/BrushCuts.h"
#include "project/CookProfile.h"

#include <assets/cook/BrushClustering.h> // CookBrushGeometry
#include <core/assets/AssetRef.h>
#include <ecs/EntityId.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

class EditorDocument;
class World;
struct BrushCookSettings;

// The settings `entity` cooks with: its own, or the defaults a brush without
// any cooks with.
[[nodiscard]] BrushCookSettings CookSettingsOf(const World& world, EntityId entity);
// Whether a brush with `settings` cooks to anything: drawn in the game, or
// colliding.
[[nodiscard]] bool CooksToAnything(const BrushCookSettings& settings);

//=============================================================================
// CollectCookBrushes — the single bridge from authored brushes to the cook.
//
// Walks the document's visible brushes, evaluates each through its modifier stack,
// tessellates every evaluated piece through BrushTessellate (the exact
// triangles the editor previews), and emits one CookBrushGeometry per piece:
// its faces with effective materials resolved against the level default, plus
// its world AABB. Grouping is per piece (not a flat face list) because the cook
// clusters whole pieces into spatial cells, so piece boundaries must survive
// collection. Both PIE (in-memory) and the offline level cook build their
// input through here, so they can never cook geometry that disagrees with the
// editor or with each other.
// (docs/plans/sencha-level-editor/05-level-cook.md §2, §7, Revision step 3)
//=============================================================================
// Chart data collected alongside the brushes when the cook bakes lighting:
// one world-unit extent per document-global chart index, the packer's input.
struct CookChartSet
{
    std::vector<Vec2d> Extents;
};

// A brush whose modifier stack could not be evaluated under the policy, or
// whose cut can never be made under it: the cook must refuse rather than ship
// a result the author did not ask for.
struct CookBrushFailure
{
    EntityId                      Entity;
    std::uint32_t                 Modifier = 0; // index into the brush's modifier stack, when Cut is empty
    std::optional<BrushCutReport> Cut;
};

// Which cleanup steps the cook runs on its copy of the brushwork, and what it
// needs to know that brushes do not say: how a material looks from either side.
// Sight is given each face's effective material; without one, nothing hides
// anything.
struct CookBrushCleanupInput
{
    CookBrushCleanup                          Steps;
    std::function<FaceSight(const AssetRef&)> Sight;
};

// What the cook could not do as a brush asks, for the author to fix.
struct CookBrushNote
{
    enum class Kind : std::uint8_t
    {
        DrawnTwice,   // Entity and Other draw faces over each other with different materials; one is kept
        Uncleaned,    // Entity's hidden faces could not be worked out; it cooks with all of them
        Buried,       // Entity is a surface wholly inside solids; it cooks with all of its faces
        ShapeAsDrawn, // Entity's Box or Hull collision needs a closed outward brush; it collides as drawn
        Unseen,       // Entity is not visible in game and does not collide: it cooks to nothing
        UnknownGroup, // Entity names a cleanup group the level does not have; it cleans as Main
    };
    Kind     What = Kind::DrawnTwice;
    EntityId Entity;
    EntityId Other;
};

// The brushwork as the game draws it and as it collides. They differ where a
// brush asks (BrushCookSettings), and where a material is seen through: what
// collides hides what lies against it however it looks. A brush not colliding
// as drawn cuts nothing from the collision around it; Box and Hull shapes clean
// among themselves.
struct CookBrushStreams
{
    // Visible brushes, cleaned among themselves.
    std::vector<CookBrushGeometry> Render;
    // What collides. Absent when it would be Render: every brush is drawn,
    // collides as drawn and looks solid, so the level is cleaned once.
    std::optional<std::vector<CookBrushGeometry>> Collision;

    [[nodiscard]] const std::vector<CookBrushGeometry>& CollisionBrushes() const
    {
        return Collision.has_value() ? *Collision : Render;
    }
};

// One mesh at `transform`, tessellated into cook faces with materials resolved
// against the level default, plus its bounds in that frame. The one tessellation
// the cook and the viewport's bake share: the viewport bakes each distinct mesh
// once at identity and places it per piece, the cook flattens every piece in
// world space, and both go through here so they can never disagree about a
// triangle. `charts` as for CollectCookBrushes.
[[nodiscard]] CookBrushGeometry CollectBrushGeometry(const BrushMesh& mesh,
                                                     const Transform3f& transform,
                                                     const AssetRef& levelDefault,
                                                     CookChartSet* charts = nullptr,
                                                     float chartConeDegrees = 45.0f,
                                                     float luxelSize = 0.25f,
                                                     BrushCollinearVertices collinear = BrushCollinearVertices::Drop);

// `charts` non-null turns on lightmap chart generation for the render stream:
// every face it emits is stamped with a document-global chart id and
// per-vertex chart-space UVs (BrushLightmapCharts), and `charts` receives each
// chart's extent. `policy` is the evaluation limit: the cook's deterministic
// hard limit by default, the editor's interactive one for the viewport
// preview. Brushes that fail it emit what evaluated and are listed in
// `failures` when given.
//
// `cleanup` with any step on gathers every piece of a stream in world space
// first, cleans them together by their cleanup groups (BrushCleanup: hidden
// faces, then merge, then T-junctions), and only then charts and tessellates
// them, keeping collinear vertices so the seam vertices cleanup shares stay in
// the triangles. A brush whose cleanup is None skips all of it. Each piece
// keeps its entity, so the cell it lands in does not change. Without it, or
// with every step off, the brushes cook exactly as authored, byte for byte.
// The authored brushes are never touched. `notes` receives what the cook could
// not do as asked.
[[nodiscard]] CookBrushStreams CollectCookBrushes(
    const EditorDocument& document,
    CookChartSet* charts = nullptr,
    float chartConeDegrees = 45.0f,
    float luxelSize = 0.25f,
    const BrushEvaluationPolicy& policy = BrushEvaluationPolicy::Cook(),
    std::vector<CookBrushFailure>* failures = nullptr,
    const CookBrushCleanupInput* cleanup = nullptr,
    std::vector<CookBrushNote>* notes = nullptr);
