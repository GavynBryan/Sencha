#include "BrushCuts.h"

#include "EditorScene.h"
#include "brush/BrushBounds.h"
#include "brush/BrushSubtract.h"

#include <core/hash/Fnv1a.h>
#include <math/geometry/3d/AabbTransform.h>

#include <algorithm>
#include <memory>
#include <utility>

namespace
{
    struct PlacedCutter
    {
        EntityId       Entity;
        SubtractCutter Piece;
        Aabb3d         WorldBounds;
    };

    // Whether a brush's bounds reach another's: touching opens a room or trims
    // an open brush; only overlapping cuts a solid. The kernel closes a gap
    // below kSubtractSnap, so a brush across one is touching.
    constexpr float kTouch = static_cast<float>(kSubtractSnap);
    bool Meets(bool touching, const Aabb3d& a, const Aabb3d& b)
    {
        return touching ? PaddedBounds(a, kTouch).Intersects(b) : a.Overlaps(b);
    }

    // A closed outward solid is carved only by what overlaps it; every other
    // brush is changed by what touches it.
    bool ChangedByTouch(const BrushRecord& record)
    {
        return record.FacesInward || !record.Closed;
    }

    // A brush's pieces before any cut. What reaches a brush is read uncut, so
    // two brushes opening each other never wait on each other's result.
    const BrushEvaluated* UncutPieces(const EditorScene& scene, EntityId entity, const BrushEvaluationPolicy& policy)
    {
        const BrushComponent* brush = scene.TryGetBrush(entity);
        return brush != nullptr ? scene.GetBrushMeshStore().Evaluated(brush->Id, policy) : nullptr;
    }

    // Whether `other` draws what it and `entity` share of one plane. Persistent
    // ids are unique in a document and saved with it, so neither a drag, a
    // reload nor the cook changes who does.
    bool DrawsSharedFaces(const EditorScene& scene, EntityId other, EntityId entity)
    {
        if (!scene.IsCutter(entity))
            return false;
        // A passage hanging from this one is never opened by it, so keeps all its faces.
        return !scene.IsCutter(other) || scene.IsAncestorOf(entity, other)
            || scene.PersistentIdOf(other).Value < scene.PersistentIdOf(entity).Value;
    }

    // `uncut` with each listed piece's mesh replaced by its cut. Every mesh
    // but the record's own is copied, so nothing aliases `uncut`'s storage.
    BrushEvaluated Assemble(const BrushEvaluated& uncut, std::vector<std::pair<std::uint32_t, BrushSubtractResult>> cuts)
    {
        BrushEvaluated out;
        out.Meshes = uncut.Meshes;
        for (std::size_t i = 1; i < out.Meshes.size(); ++i)
        {
            out.Generated.push_back(std::make_unique<BrushMesh>(*uncut.Meshes[i].Mesh));
            out.Meshes[i].Mesh = out.Generated.back().get();
        }
        out.Pieces = uncut.Pieces;
        for (BrushPiece& piece : out.Pieces)
            piece.Mesh = out.Meshes[piece.MeshIndex].Mesh;
        for (auto& [ordinal, cut] : cuts)
        {
            BrushPiece& piece = out.Pieces[ordinal];
            const BrushEvaluatedMesh& from = uncut.Meshes[piece.MeshIndex];
            out.Generated.push_back(std::make_unique<BrushMesh>(std::move(cut.Mesh)));
            BrushEvaluatedMesh minted = MakeBrushEvaluatedMesh(*out.Generated.back());
            minted.MintedBy = from.MintedBy;
            minted.MintedFrom = piece.MeshIndex;
            minted.Role = from.Role;
            minted.ToSource = ComposeBrushElementMaps(cut.ToSource, from.ToSource);
            out.Meshes.push_back(std::move(minted));
            piece.Mesh = out.Meshes.back().Mesh;
            piece.MeshIndex = static_cast<std::uint32_t>(out.Meshes.size() - 1);
        }
        out.SourcePiece = uncut.SourcePiece;
        out.Stages = uncut.Stages;
        out.Status = uncut.Status;
        out.FailedModifier = uncut.FailedModifier;
        out.LocalBounds = PieceSetLocalBounds(out.Meshes, out.Pieces);
        return out;
    }
}

std::string_view BrushCutReportText(const BrushCutReport& report)
{
    const bool byCutter = report.Cutter.IsValid();
    switch (report.Status)
    {
    case SolidBooleanStatus::Ok: return "is cut";
    case SolidBooleanStatus::NotClosed:
        return byCutter ? "is cut by a brush that is not a closed solid"
                        : "is open, so it has no inside to cut";
    case SolidBooleanStatus::NoVolume:
        return byCutter ? "is cut by a brush that encloses no volume"
                        : "encloses no volume, so it has no inside to cut";
    case SolidBooleanStatus::Rejected: return "could not be cut";
    case SolidBooleanStatus::OverBudget: return "needs more triangles than one cut allows";
    }
    return "could not be cut";
}

std::string BrushCutPreviewText(const BrushCutReport& report)
{
    std::string text(BrushCutReportText(report));
    if (report.Status == SolidBooleanStatus::OverBudget)
        text += " (editor.brush.preview_cut_budget)";
    if (report.Status != SolidBooleanStatus::Ok)
        text += "; it shows uncut";
    return text;
}

bool BrushCutReportIsError(const BrushCutReport& report)
{
    switch (report.Status)
    {
    case SolidBooleanStatus::NotClosed:
    case SolidBooleanStatus::NoVolume: return report.Cutter.IsValid();
    case SolidBooleanStatus::Rejected: return true;
    case SolidBooleanStatus::Ok:
    case SolidBooleanStatus::OverBudget: return false;
    }
    return true;
}

std::span<const EntityId> BrushCutReportCulprits(const BrushCutReport& report)
{
    if (report.Status == SolidBooleanStatus::Ok)
        return {};
    return report.Cutter.IsValid() ? std::span(&report.Cutter, 1) : std::span(report.Cutters);
}

void BrushCuts::RefreshCutters(const EditorScene& scene, const BrushEvaluationPolicy& policy) const
{
    const World& world = scene.GetRegistry().Components;
    const CuttersKey key{ .Store = scene.GetBrushMeshStore().ChangeCount(),
                          .Membership = scene.MembershipVersion(),
                          .Structure = world.StructuralVersion(),
                          .Visibility = scene.VisibilityVersion(),
                          .Transforms = scene.TransformVersion(),
                          .MaxPieces = policy.MaxPieces };
    if (CuttersKey_ == key)
        return;
    CuttersKey_ = key;
    std::unordered_map<EntityId, CutterFacts, EntityIdHash> before;
    for (const std::vector<CutterFacts>* list : { &Cutters_, &Rooms_ })
        for (const CutterFacts& facts : *list)
            before.emplace(facts.Entity, facts);
    Cutters_.clear();
    Rooms_.clear();
    bool innerCutter = false;
    std::uint32_t order = 0;
    for (EntityId entity : scene.GetAllEntities())
    {
        ++order;
        const BrushRecord* record = scene.TryGetBrushRecord(entity);
        const bool cutter = scene.IsCutter(entity);
        if (record == nullptr || (!cutter && !ChangedByTouch(*record)) || !scene.IsEntityEffectivelyVisible(entity))
            continue;
        const Transform3f* toWorld = scene.TryGetWorldTransform(entity);
        if (toWorld == nullptr)
            continue;
        std::uint64_t stamp = kFnv1aOffsetBasis;
        HashFnv1aValue(stamp, entity);
        HashFnv1aValue(stamp, scene.PersistentIdOf(entity).Value);
        if (cutter)
            for (EntityId up = scene.GetParent(entity); up.IsValid(); up = scene.GetParent(up))
                HashFnv1aValue(stamp, up);
        HashFnv1aValue(stamp, record->Revision);
        HashFnv1aValue(stamp, *toWorld);
        HashFnv1aValue(stamp, policy.MaxPieces);
        // Unchanged since the last refresh: its bounds are too.
        Aabb3d bounds;
        if (const auto was = before.find(entity); was != before.end() && was->second.Stamp == stamp)
            bounds = was->second.WorldBounds;
        else
        {
            const BrushEvaluated* pieces = UncutPieces(scene, entity, policy);
            if (pieces == nullptr || pieces->Pieces.empty())
                continue;
            bounds = TransformAabb(pieces->LocalBounds, toWorld->ToMat4());
        }
        (cutter ? Cutters_ : Rooms_)
            .push_back(CutterFacts{ entity, stamp, bounds, order, record->FacesInward, !record->Closed });
        innerCutter = innerCutter || (cutter && record->FacesInward);
    }
    if (!innerCutter)
        Rooms_.clear();

    // Where anything that reaches brushes left or arrived: only brushes there
    // can be reached differently now.
    bool moved = false;
    const auto log = [&](const Aabb3d& bounds) {
        if (!moved)
            ++Generation_;
        moved = true;
        Moves_.push_back(Move{ Generation_, bounds });
    };
    for (const std::vector<CutterFacts>* list : { &Cutters_, &Rooms_ })
        for (const CutterFacts& facts : *list)
        {
            const auto was = before.find(facts.Entity);
            if (was != before.end() && was->second.Stamp == facts.Stamp && was->second.Inner == facts.Inner
                && was->second.Open == facts.Open)
            {
                before.erase(was);
                continue;
            }
            if (was != before.end())
            {
                log(was->second.WorldBounds);
                before.erase(was);
            }
            log(facts.WorldBounds);
        }
    for (const auto& [entity, facts] : before)
        log(facts.WorldBounds);
    if (Moves_.size() > kMovesKept)
    {
        const auto keep = Moves_.end() - static_cast<std::ptrdiff_t>(kMovesKept / 2);
        Forgotten_ = (keep - 1)->Generation;
        Moves_.erase(Moves_.begin(), keep);
    }
}

std::vector<const BrushCuts::CutterFacts*> BrushCuts::Reaching(const EditorScene& scene, EntityId entity,
                                                               const BrushEvaluated& uncut,
                                                               const Transform3f& world) const
{
    const BrushRecord* record = scene.TryGetBrushRecord(entity);
    if (record == nullptr)
        return {};
    // A closed brush is cut only by cutters of its own orientation; an open
    // brush only by passages, never by a violet cutter; a passage also by the
    // rooms it meets.
    const bool open = !record->Closed;
    const bool passage = record->FacesInward && scene.IsCutter(entity);
    const bool touching = ChangedByTouch(*record);
    const Aabb3d bounds = TransformAabb(uncut.LocalBounds, world.ToMat4());
    std::vector<const CutterFacts*> reaching;
    const auto consider = [&](const CutterFacts& other) {
        if (other.Entity != entity && Meets(touching, bounds, other.WorldBounds))
            reaching.push_back(&other);
    };
    for (const CutterFacts& cutter : Cutters_)
        if ((open ? cutter.Inner : cutter.Inner == record->FacesInward) && !scene.IsAncestorOf(cutter.Entity, entity))
            consider(cutter);
    if (passage)
    {
        for (const CutterFacts& room : Rooms_)
            consider(room);
        std::ranges::sort(reaching, {}, &CutterFacts::Order);
    }
    return reaching;
}

std::uint64_t BrushCuts::Inputs(const EditorScene& scene, EntityId entity, const BrushEvaluated& uncut,
                                const BrushEvaluationPolicy& policy) const
{
    RefreshCutters(scene, policy);
    const Transform3f* world = scene.TryGetWorldTransform(entity);
    const BrushRecord* record = scene.TryGetBrushRecord(entity);
    if (Cutters_.empty() || world == nullptr || record == nullptr || scene.RoleOf(entity) != BrushRole::Solid)
        return 0;

    // What the cut depends on of the brush itself: its record, where it is,
    // and the policy. A reach answer also depends on what the brush hangs
    // from, since a cutter never reaches its own descendants.
    std::uint64_t own = kFnv1aOffsetBasis;
    HashFnv1aValue(own, record->Revision);
    HashFnv1aValue(own, *world);
    HashFnv1aValue(own, policy.MaxPieces);
    HashFnv1aValue(own, policy.MaxCutTriangles);
    std::uint64_t asked = own;
    for (EntityId up = scene.GetParent(entity); up.IsValid(); up = scene.GetParent(up))
        HashFnv1aValue(asked, up);
    Reach& reach = Reach_[entity];
    if (reach.Own == asked && reach.Generation >= Forgotten_)
    {
        // Newest first, stopping at the first move it has already seen.
        bool disturbed = false;
        for (auto move = Moves_.rbegin(); move != Moves_.rend() && move->Generation > reach.Generation; ++move)
            disturbed = disturbed || move->Bounds.Intersects(reach.Bounds);
        if (!disturbed)
        {
            reach.Generation = Generation_;
            return reach.Inputs;
        }
    }

    const std::vector<const CutterFacts*> reaching = Reaching(scene, entity, uncut, *world);
    std::uint64_t hash = 0;
    if (!reaching.empty())
    {
        hash = own;
        for (const CutterFacts* cutter : reaching)
        {
            HashFnv1aValue(hash, cutter->Stamp);
            HashFnv1aValue(hash, DrawsSharedFaces(scene, cutter->Entity, entity));
        }
        hash = hash == 0 ? 1 : hash;
    }
    reach = Reach{ asked, Generation_, PaddedBounds(TransformAabb(uncut.LocalBounds, world->ToMat4()), kTouch), hash };
    return hash;
}

std::uint64_t BrushCuts::InputsOf(const EditorScene& scene, EntityId entity, const BrushEvaluationPolicy& policy) const
{
    const BrushEvaluated* uncut = UncutPieces(scene, entity, policy);
    return uncut != nullptr ? Inputs(scene, entity, *uncut, policy) : 0;
}

const BrushEvaluated* BrushCuts::Evaluate(const EditorScene& scene, EntityId entity, const BrushEvaluated& uncut,
                                          const BrushEvaluationPolicy& policy)
{
    const std::uint64_t inputs = Inputs(scene, entity, uncut, policy);
    if (inputs == 0)
    {
        Entries.erase(entity);
        return &uncut;
    }

    Entry& entry = Entries[entity];
    if (entry.Inputs == inputs)
        return entry.Cut ? &entry.Value : &uncut;
    entry.Inputs = inputs;
    entry.Value = {};
    const std::vector<const CutterFacts*> reachers = Reaching(scene, entity, uncut, *scene.TryGetWorldTransform(entity));
    entry.Cut = CutInto(scene, entity, uncut, reachers, policy, entry.Report, entry.Value);
    return entry.Cut ? &entry.Value : &uncut;
}

std::optional<BrushEvaluated> BrushCuts::CutBy(const EditorScene& scene, EntityId entity,
                                               std::span<const EntityId> only,
                                               const BrushEvaluationPolicy& policy) const
{
    const BrushEvaluated* uncut = UncutPieces(scene, entity, policy);
    if (uncut == nullptr || Inputs(scene, entity, *uncut, policy) == 0)
        return std::nullopt;
    std::vector<const CutterFacts*> reachers = Reaching(scene, entity, *uncut, *scene.TryGetWorldTransform(entity));
    std::erase_if(reachers, [&](const CutterFacts* facts) { return std::ranges::find(only, facts->Entity) == only.end(); });
    BrushCutReport report;
    BrushEvaluated cut;
    if (reachers.empty() || !CutInto(scene, entity, *uncut, reachers, policy, report, cut))
        return std::nullopt;
    return cut;
}

bool BrushCuts::CutInto(const EditorScene& scene, EntityId entity, const BrushEvaluated& uncut,
                        std::span<const CutterFacts* const> reachers, const BrushEvaluationPolicy& policy,
                        BrushCutReport& out, BrushEvaluated& value) const
{
    const Transform3f& world = *scene.TryGetWorldTransform(entity);
    const bool touching = ChangedByTouch(*scene.TryGetBrushRecord(entity));
    std::vector<PlacedCutter> placed;
    for (const CutterFacts* facts : reachers)
    {
        const EntityId cutter = facts->Entity;
        const BrushEvaluated* pieces = UncutPieces(scene, cutter, policy);
        if (pieces == nullptr)
            continue;
        const Transform3f& cutterWorld = *scene.TryGetWorldTransform(cutter);
        // An open brush meets a passage only where it lies flush against it.
        const bool flush = facts->Open && !scene.IsCutter(cutter);
        const bool drawsShared = DrawsSharedFaces(scene, cutter, entity);
        ForEachPieceWorldBounds(*pieces, cutterWorld, [&](const BrushPiece& piece, const Aabb3d& bounds) {
            placed.push_back(PlacedCutter{
                cutter, SubtractCutter{ piece.Mesh, PieceWorldTransform(cutterWorld, piece), flush, drawsShared },
                bounds });
        });
    }

    BrushCutReport report;
    std::vector<std::pair<std::uint32_t, BrushSubtractResult>> cuts;
    for (const BrushPiece& piece : uncut.Pieces)
    {
        if (piece.Mesh == nullptr || piece.Mesh->Faces.empty())
            continue;
        const Transform3f pieceWorld = PieceWorldTransform(world, piece);
        const Aabb3d bounds = BrushWorldBounds(*piece.Mesh, pieceWorld);
        std::vector<SubtractCutter> reaching;
        std::vector<EntityId> reachingEntities;
        for (const PlacedCutter& cutter : placed)
            if (Meets(touching, bounds, cutter.WorldBounds))
            {
                reaching.push_back(cutter.Piece);
                reachingEntities.push_back(cutter.Entity);
            }
        if (reaching.empty())
            continue;
        BrushSubtractResult cut = SubtractFromBrush(*piece.Mesh, pieceWorld, reaching, policy.MaxCutTriangles);
        // A failed cut is every reaching cutter's; a made one is only theirs
        // that took something away.
        bool removed = false;
        for (std::size_t c = 0; c < reachingEntities.size(); ++c)
        {
            const bool counts = cut.Status != SolidBooleanStatus::Ok || cut.Removes[c] != 0;
            removed = removed || (cut.Status == SolidBooleanStatus::Ok && counts);
            if (counts && std::ranges::find(report.Cutters, reachingEntities[c]) == report.Cutters.end())
                report.Cutters.push_back(reachingEntities[c]);
        }
        if (cut.Status != SolidBooleanStatus::Ok)
        {
            report.Status = cut.Status;
            const bool namesCutter = cut.Status == SolidBooleanStatus::NotClosed
                || cut.Status == SolidBooleanStatus::NoVolume;
            if (namesCutter && cut.FailedInput > 0)
                report.Cutter = reachingEntities[cut.FailedInput - 1];
            break;
        }
        if (removed)
            cuts.emplace_back(piece.Ordinal, std::move(cut));
    }

    std::ranges::sort(report.Cutters, {}, [&](EntityId cutter) {
        return std::ranges::find(reachers, cutter, &CutterFacts::Entity) - reachers.begin();
    });
    const bool cut = report.Status == SolidBooleanStatus::Ok && !cuts.empty();
    out = std::move(report);
    if (cut)
        value = Assemble(uncut, std::move(cuts));
    return cut;
}

const BrushCutReport* BrushCuts::ReportOf(EntityId entity) const
{
    const auto it = Entries.find(entity);
    return it != Entries.end() ? &it->second.Report : nullptr;
}

std::vector<EntityId> BrushCuts::TargetsOf(EntityId cutter) const
{
    std::vector<EntityId> targets;
    for (const auto& [entity, entry] : Entries)
        if (std::find(entry.Report.Cutters.begin(), entry.Report.Cutters.end(), cutter) != entry.Report.Cutters.end())
            targets.push_back(entity);
    return targets;
}

void BrushCuts::Forget(EntityId entity)
{
    Entries.erase(entity);
    Reach_.erase(entity);
}

void BrushCuts::Clear()
{
    Entries.clear();
    Cutters_.clear();
    Rooms_.clear();
    CuttersKey_.reset();
    Reach_.clear();
    Moves_.clear();
    Forgotten_ = Generation_;
}
