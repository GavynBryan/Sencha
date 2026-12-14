#pragma once

#include "brush/BrushEvaluation.h"
#include "brush/SolidBoolean.h"

#include <ecs/EntityId.h>

#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/Transform3d.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

class EditorScene;

// A brush's pieces before any cut, or null when the entity has no brush. What
// reaches a brush is read uncut, so two brushes opening each other never wait
// on each other's result.
[[nodiscard]] const BrushEvaluated* UncutPieces(const EditorScene& scene, EntityId entity,
                                                const BrushEvaluationPolicy& policy);

// How a brush the cutters reach was cut. Any status but Ok leaves the whole
// brush as authored: a brush is never shown or cooked half cut.
struct BrushCutReport
{
    SolidBooleanStatus    Status = SolidBooleanStatus::Ok;
    EntityId              Cutter;  // the brush a NotClosed or NoVolume names; invalid when it is this one
    // Every brush that cut or opened this one, or, when the cut failed, every
    // one that reached it; in scene order.
    std::vector<EntityId> Cutters;
};

// What a report means to the mapper, as a clause after the brush's name.
[[nodiscard]] std::string_view BrushCutReportText(const BrushCutReport& report);
// The same for the viewport's own cut: also that the brush shows uncut, and
// the setting that raises a budget it went over.
[[nodiscard]] std::string BrushCutPreviewText(const BrushCutReport& report);
// Errors are input that can never cut; the rest is a brush left uncut for now.
[[nodiscard]] bool BrushCutReportIsError(const BrushCutReport& report);
// The cutters a failed report holds to account: the one at fault, or every
// cutter of a cut that failed as a whole.
[[nodiscard]] std::span<const EntityId> BrushCutReportCulprits(const BrushCutReport& report);

// The second stage of brush evaluation: each solid brush's pieces with every
// cutter that reaches them subtracted (docs/plans/brush-subtract-and-cook-cleanup.md,
// section 4). A cutter is a brush whose stack holds an enabled Subtract. It
// reaches a brush in the same scene when it is effectively visible, the brush
// is not one of its descendants, and their pieces' bounds meet:
//  - an outward cutter reaches outward solids it overlaps, and carves them;
//  - an Inner cutter reaches rooms (Inner brushes) it overlaps or touches, and
//    opens them; every room and Inner cutter it meets opens it in turn, so its
//    faces outside them draw the passage;
//  - an Inner cutter reaches an open brush (a lone face, or a brush with a
//    face separated) it overlaps or touches, and trims each face of it that
//    lies inside it or flush against it from behind. An open brush opens a
//    passage only where one of its faces lies flush against it, and only the
//    passage face it lies on. An outward cutter never reaches an open brush.
// Rooms never open each other without one. Subtracting a union has no order,
// so nothing about the result depends on which cutter came first.
//
// Cached per entity on a hash of everything the result depends on: the
// brush's record and world transform, the policy, and the record and world
// transform of each brush whose bounds reach it, so moving one cutter recuts
// only the brushes it leaves or enters. Those brushes' facts are refreshed when
// the scene's records, membership, structure, world transforms
// (EditorScene::TransformVersion) or visibility change: exactly as current
// as every other world-space read of the scene. A refresh logs where anything
// that reaches brushes moved, so a brush asks again what reaches it only when
// it changed itself or a move touched its bounds: a still scene scans nothing.
class BrushCuts
{
public:
    // `uncut` cut by every cutter reaching it, or `uncut` itself when none
    // does or the cut cannot be made (the report says which). The result
    // holds its own copies of every mesh but the record's, so it outlives
    // `uncut` and is valid until the next call for this entity.
    [[nodiscard]] const BrushEvaluated* Evaluate(const EditorScene& scene, EntityId entity,
                                                 const BrushEvaluated& uncut, const BrushEvaluationPolicy& policy);

    // `entity`'s pieces cut by the brushes in `only` among those reaching it,
    // as Apply bakes them; nullopt when they take nothing away or the cut
    // cannot be made. Not cached: for a one-off edit, not for drawing.
    [[nodiscard]] std::optional<BrushEvaluated> CutBy(const EditorScene& scene, EntityId entity,
                                                      std::span<const EntityId> only,
                                                      const BrushEvaluationPolicy& policy) const;

    // What decides `entity`'s cut now; 0 when no cutter could reach it. Part of
    // the placement key, so retained layers rebuild when a cutter moves.
    [[nodiscard]] std::uint64_t InputsOf(const EditorScene& scene, EntityId entity,
                                         const BrushEvaluationPolicy& policy) const;

    // The last evaluation's report for `entity`, or null before one.
    [[nodiscard]] const BrushCutReport* ReportOf(EntityId entity) const;
    // Every brush the last evaluations found `cutter` reaching.
    [[nodiscard]] std::vector<EntityId> TargetsOf(EntityId cutter) const;
    // Every report with a problem, by brush, in no particular order.
    template <class F>
    void ForEachProblem(F&& fn) const
    {
        for (const auto& [entity, entry] : Entries)
            if (entry.Report.Status != SolidBooleanStatus::Ok)
                fn(entity, entry.Report);
    }

    void Forget(EntityId entity);
    void Clear();

private:
    struct Entry
    {
        std::uint64_t  Inputs = 0;
        bool           Cut = false; // Value holds the cut; otherwise the brush is its uncut self
        BrushEvaluated Value;
        BrushCutReport Report;
    };

    // A brush that can reach others: a cutter, or a room or open brush an
    // Inner cutter may meet.
    struct CutterFacts
    {
        EntityId      Entity;
        std::uint64_t Stamp = 0; // its record revision and world transform, folded
        Aabb3d        WorldBounds;
        std::uint32_t Order = 0; // in scene order
        bool          Inner = false;
        bool          Open = false; // has no inside: meets a passage only flush against it
    };
    struct CuttersKey
    {
        std::uint64_t Store = 0;
        std::uint64_t Membership = 0;
        std::uint64_t Structure = 0;
        std::uint64_t Visibility = 0;
        std::uint64_t Transforms = 0;
        std::uint32_t MaxPieces = 0;

        bool operator==(const CuttersKey&) const = default;
    };

    void RefreshCutters(const EditorScene& scene, const BrushEvaluationPolicy& policy) const;
    // The visible brushes, other than `entity` and its ancestors, that reach
    // `entity` (`uncut` placed at `world`), in scene order.
    [[nodiscard]] std::vector<const CutterFacts*> Reaching(const EditorScene& scene, EntityId entity,
                                                           const BrushEvaluated& uncut, const Transform3f& world) const;
    [[nodiscard]] std::uint64_t Inputs(const EditorScene& scene, EntityId entity, const BrushEvaluated& uncut,
                                       const BrushEvaluationPolicy& policy) const;
    // `uncut` cut by `reachers` into `value`; whether anything was taken away
    // and the cut made. `out` reports how it went either way.
    bool CutInto(const EditorScene& scene, EntityId entity, const BrushEvaluated& uncut,
                 std::span<const CutterFacts* const> reachers, const BrushEvaluationPolicy& policy,
                 BrushCutReport& out, BrushEvaluated& value) const;

    // Each brush's last answer to what reaches it, kept while the brush is
    // unchanged and nothing that reaches brushes has moved over its bounds.
    struct Reach
    {
        std::uint64_t Own = 0;        // the brush's own inputs and ancestors, folded
        std::uint64_t Generation = 0; // the moves it has seen
        Aabb3d        Bounds;
        std::uint64_t Inputs = 0;
    };
    // Bounds a brush that reaches others left or arrived at, in generation order.
    struct Move
    {
        std::uint64_t Generation = 0;
        Aabb3d        Bounds;
    };
    static constexpr std::size_t kMovesKept = 1024;

    std::unordered_map<EntityId, Entry, EntityIdHash> Entries;
    mutable std::unordered_map<EntityId, Reach, EntityIdHash> Reach_;
    mutable std::vector<Move> Moves_;
    mutable std::uint64_t Generation_ = 0;
    mutable std::uint64_t Forgotten_ = 0; // answers older than this cannot be checked against the log
    mutable std::vector<CutterFacts> Cutters_;
    mutable std::vector<CutterFacts> Rooms_; // rooms and open brushes; only while an Inner cutter exists
    mutable std::optional<CuttersKey> CuttersKey_;
};
