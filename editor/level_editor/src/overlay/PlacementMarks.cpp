#include "PlacementMarks.h"

#include "EditorOverlayState.h"

#include "EditorTheme.h"
#include "authoring/PlaceIcons.h"
#include "document/DocumentSerialization.h"
#include "document/placement/PlacementSession.h"

#include <world/serialization/ComponentSerializerRegistry.h>

#include <algorithm>
#include <format>

namespace
{
constexpr float kMarkWidth = 2.0f;

[[nodiscard]] IconId EntityMarker(const PlacementSubject& subject)
{
    if (subject.Key.empty())
        return IconId::Empty;
    const IComponentSerializer* serializer = EditorSceneSerializers().FindByJsonKey(subject.Key);
    return serializer != nullptr ? PlaceIconOf(*serializer) : IconId::None;
}

// The line it runs along, a cross where each joint will be, and how many links it takes.
void AppendChainMarks(const ChainPlan& chain, const Vec4& color, EditorOverlayState& overlay)
{
    std::vector<WorldSegmentRequest>& strokes = overlay.Placement.Strokes;
    const auto stroke = [&](Vec3d from, Vec3d to) {
        strokes.push_back({ .From = from, .To = to, .Color = color, .Thickness = kMarkWidth });
    };
    stroke(chain.From.Point, chain.To.Point);
    if (chain.Links.empty())
        return;
    const float reach = 0.25f * chain.Link.Length;
    for (const Vec3d& joint : chain.Joints)
        for (const Vec3d& axis : { Vec3d::Right(), Vec3d::Forward() })
        {
            const Vec3d arm = chain.JointTurn.RotateVector(axis) * reach;
            stroke(joint - arm, joint + arm);
        }
    overlay.Labels.push_back({ .World = (chain.From.Point + chain.To.Point) * 0.5f,
                               .Color = color,
                               .Text = std::format("{} links", chain.Links.size()) });
}
} // namespace

void AppendPlacementMarks(const PlacementSession& session, float gridSpacing, EditorOverlayState& overlay)
{
    overlay.Placement.Clear();
    const PendingPlacement* pending = session.Pending();
    if (pending == nullptr)
        return;

    const Vec4 color = pending->Refusal.empty() ? EditorTheme::PlacementMark : EditorTheme::ProblemError;
    if (pending->Chain)
    {
        AppendChainMarks(*pending->Chain, color, overlay);
        return;
    }
    const float reach = std::max(0.25f, gridSpacing * 0.5f);
    const Vec3d at = pending->Site.Point;
    const Vec3d facing = pending->Placement.Rotation.RotateVector(Vec3d::Forward());
    const Vec3d side = pending->Placement.Rotation.RotateVector(Vec3d::Right());
    const Vec3d up = pending->Site.Up;
    const Vec3d tip = at + facing * (reach * 2.0f);
    const Vec3d heel = tip - facing * (reach * 0.5f);

    std::vector<WorldSegmentRequest>& strokes = overlay.Placement.Strokes;
    const auto stroke = [&](Vec3d from, Vec3d to) {
        strokes.push_back({ .From = from, .To = to, .Color = color, .Thickness = kMarkWidth });
    };
    stroke(at - side * reach, at + side * reach);
    stroke(at - up * reach, at + up * reach);
    stroke(at, tip);
    stroke(tip, heel + side * (reach * 0.35f));
    stroke(tip, heel - side * (reach * 0.35f));

    if (pending->Subject.What == PlacementSubject::Kind::Entity)
        overlay.Markers.push_back({ .World = at, .Icon = EntityMarker(pending->Subject), .Selected = false });
}
