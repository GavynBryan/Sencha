#include "ChainPlan.h"

#include "PlacementResolver.h"

#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/JointAuthoring.h"
#include "document/SceneAlone.h"

#include <core/logging/LoggingProvider.h>
#include <physics/components/Collider.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <optional>
#include <utility>

namespace
{
constexpr int kMostLinks = 200;
constexpr float kSlack = 1e-3f; // of a link: lengths this near are the same

struct Extent
{
    Vec3d Axis = Vec3d::Up(); // in the shape's frame
    float Length = 0.0f;
    float Spacing = 0.0f;
};

Extent LongestOf(const CollisionShape& shape)
{
    switch (shape.Type)
    {
    case CollisionShapeType::Sphere:
        return { .Length = 2.0f * shape.Radius, .Spacing = 2.0f * shape.Radius };
    case CollisionShapeType::Capsule:
        return { .Length = 2.0f * (shape.HalfHeight + shape.Radius), .Spacing = 2.0f * shape.HalfHeight };
    case CollisionShapeType::Box: break;
    }
    const Vec3d& half = shape.HalfExtents;
    const float longest = std::max({ half.X, half.Y, half.Z });
    // Up wins a tie, so a cube hangs as it was made.
    const Vec3d axis = half.Y == longest ? Vec3d::Up() : half.X == longest ? Vec3d::Right() : Vec3d::Backward();
    return { .Axis = axis, .Length = 2.0f * longest, .Spacing = 2.0f * longest };
}

std::string RefusalOf(const EditorScene& scene, const std::vector<EntityId>& tops)
{
    if (tops.size() != 1)
        return std::format("a link is one thing with the rest under it, and this has {} at its top", tops.size());
    if (scene.TryGetBrush(tops.front()) != nullptr)
        return "its top is a brush, which is part of the level; give a link a mesh and a collider";
    if (!CanHoldJoint(scene, tops.front()))
        return "its top has no collider, so a joint cannot hold it";
    if (!IsDynamicBody(scene, tops.front()))
        return "its top does not move; a link needs a Rigid Body whose motion is Dynamic";
    return {};
}

int GapsFor(float reach, float spacing, float length)
{
    // A float too large to count is refused as it is, and is no int to cast.
    const float wanted = std::ceil(reach / spacing - kSlack);
    if (!(wanted < static_cast<float>(kMostLinks)))
        return kMostLinks;
    int gaps = static_cast<int>(wanted);
    // Drawn together no further than keeps links two apart from touching.
    while (gaps > 1 && 2.0f * reach / static_cast<float>(gaps) <= length * (1.0f + kSlack))
        --gaps;
    return gaps;
}

std::string RefusalOf(const ChainLink& link, float spacing, const ChainEnd& from, const ChainEnd& to)
{
    const float length = (to.Point - from.Point).Magnitude();
    if (to.Body.IsValid() && from.Body == to.Body)
        return "the chain would end on the thing it starts from";
    if (!(2.0f * spacing > link.Length * (1.0f + kSlack)))
        return std::format("links {:.3g} m apart would touch the ones two along; a {:.3g} m link needs more than {:.3g} m",
                           spacing, link.Length, 0.5f * link.Length);
    if (length < link.Length * (1.0f - kSlack))
        return std::format("{:.3g} m is shorter than one link, which is {:.3g} m", length, link.Length);
    if (GapsFor(length - link.Length, spacing, link.Length) >= kMostLinks)
        return std::format("that is more than {} links", kMostLinks);
    return {};
}

// What the placement called `id`; nothing when it recorded no such thing.
std::optional<SceneElementPath> PathOf(const SceneInstanceRecord* record, PersistentEntityId id)
{
    if (record == nullptr)
        return std::nullopt;
    const auto found = std::ranges::find(record->EntityIds, id, &std::pair<SceneElementPath, PersistentEntityId>::second);
    return found != record->EntityIds.end() ? std::optional(found->first) : std::nullopt;
}
} // namespace

ChainLinkReading ReadChainLink(const std::string& prefab, const EditorDocument& document)
{
    // Only the collider is read, so what its assets would say is not wanted.
    LoggingProvider silent;
    std::string error;
    const SceneAlone alone = PlaceSceneAlone(prefab, document.ContentRoots(), nullptr, silent, &error);
    if (alone.Document == nullptr)
        return { .Refusal = error };
    const EditorScene& scene = alone.Document->GetScene();
    const std::vector<EntityId> tops = scene.ChildrenOf(alone.Root);
    if (std::string refusal = RefusalOf(scene, tops); !refusal.empty())
        return { .Refusal = std::move(refusal) };

    const EntityId body = tops.front();
    const Transform3f pose = *scene.TryGetLocalTransform(body);
    const CollisionShape shape = ScaledCollisionShape(scene.GetRegistry().Components.TryGet<Collider>(body)->Shape, pose.Scale);
    const Extent extent = LongestOf(shape);
    ChainLinkReading reading{ .Link = { .BodyPose = pose,
                                        .Middle = pose.Position + pose.Rotation.RotateVector(shape.Center),
                                        .Axis = pose.Rotation.RotateVector(shape.Orientation.RotateVector(extent.Axis)),
                                        .Length = extent.Length,
                                        .Spacing = extent.Spacing } };
    const SceneInstanceRecord* record =
        alone.Document->FindSceneInstance(alone.Document->SceneInstanceOwnerOf(body));
    const std::optional<SceneElementPath> path = PathOf(record, scene.PersistentIdOf(body));
    if (!path)
        return { .Refusal = "the placement does not say which of its things is the top, so a joint cannot name it" };
    reading.Link.Body = *path;
    return reading;
}

ChainEnd ReadChainEnd(const EditorDocument& document, const PlacementLanding& landing)
{
    const EditorScene& scene = document.GetScene();
    ChainEnd end{ .Point = landing.Site.Point, .IsHeld = landing.On.IsValid() };
    if (end.IsHeld && CanHoldJoint(scene, landing.On))
    {
        end.Body = scene.PersistentIdOf(landing.On);
        end.CanMove = IsDynamicBody(scene, landing.On);
    }
    return end;
}

ChainPlan PlanChain(const ChainLink& link, const ChainSettings& settings, const ChainEnd& from, const ChainEnd& to)
{
    ChainPlan plan{ .Link = link, .Settings = settings, .From = from, .To = to };
    plan.From.IsHeld = true;
    const float spacing = settings.Spacing > 0.0f ? settings.Spacing : link.Spacing;
    plan.Refusal = RefusalOf(link, spacing, from, to);
    if (!plan.Refusal.empty())
        return plan;

    const Vec3d whole = to.Point - from.Point;
    const Vec3d along = whole.Normalized();
    const float reach = std::max(0.0f, whole.Magnitude() - link.Length);
    const int gaps = GapsFor(reach, spacing, link.Length);
    const float step = gaps > 0 ? reach / static_cast<float>(gaps) : 0.0f;

    // The link's own axis and side, taken to the chain's.
    const Quatf own = PlacementTransform(SiteOnPlane(Vec3d::Zero(), link.Axis, Vec3d::Forward()), 0.0f).Rotation;
    const PlacementSite site = SiteOnPlane(from.Point, along * -1.0f, Vec3d::Forward());
    plan.JointTurn = PlacementTransform(site, 0.0f).Rotation;
    plan.Joints.push_back(from.Point);
    for (int index = 0; index <= gaps; ++index)
    {
        const bool isTurned = settings.TurnsEveryOther && index % 2 == 1;
        const float middle = 0.5f * link.Length + step * static_cast<float>(index);
        Transform3f placement = Transform3f::Identity();
        placement.Rotation = PlacementTransform(site, isTurned ? std::numbers::pi_v<float> / 2.0f : 0.0f).Rotation
                           * own.Conjugate();
        placement.Position = from.Point + along * middle - placement.Rotation.RotateVector(link.Middle);
        plan.Links.push_back(placement);
        if (index < gaps)
            plan.Joints.push_back(from.Point + along * (middle + 0.5f * step));
    }
    if (to.IsHeld)
        plan.Joints.push_back(to.Point);
    return plan;
}
