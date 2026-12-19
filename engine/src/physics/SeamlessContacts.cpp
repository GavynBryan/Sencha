#include "SeamlessContacts.h"

#include <Jolt/Core/STLLocalAllocator.h>
#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Collision/CollisionDispatch.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <algorithm>
#include <utility>

namespace
{
// One degree: how near a contact's direction is to a face's for it to be that face's own, and how far a
// face turns up from its neighbour before their edge is a corner.
constexpr float kAlongFace = 0.999848f;
constexpr float kRise = 0.017452f;
constexpr float kSameCornerSquared = 1.0e-8f;
// The part of an edge at each end that is its corner.
constexpr float kAtCorner = 1.0e-6f;

using Hit = JPH::CollideShapeResult;
// Room for the hits of an ordinary pair, so that only an unusual one allocates.
using Hits = JPH::Array<Hit, JPH::STLLocalAllocator<Hit, 16>>;

// Not of unit length; zero for what is no face.
JPH::Vec3 NormalOf(const Hit& hit)
{
    const auto& face = hit.mShape2Face;
    return face.size() < 3 ? JPH::Vec3::sZero() : (face[1] - face[0]).Cross(face[2] - face[0]);
}

bool IsAlongItsFace(const Hit& hit)
{
    const JPH::Vec3 normal = NormalOf(hit);
    const float length = normal.Length();
    return length < 1.0e-6f || -normal.Dot(hit.mPenetrationAxis) > kAlongFace * length * hit.mPenetrationAxis.Length();
}

// How far along the edge the point of it nearest to `point` is, from 0 to 1.
float NearestAlong(JPH::Vec3Arg from, JPH::Vec3Arg to, JPH::Vec3Arg point)
{
    const JPH::Vec3 edge = to - from;
    const float lengthSquared = edge.LengthSq();
    return lengthSquared > 0.0f ? std::clamp((point - from).Dot(edge) / lengthSquared, 0.0f, 1.0f) : 0.0f;
}

// The ends of the edge of its face that the contact is nearest, or one corner twice.
std::pair<JPH::Vec3, JPH::Vec3> NearestEdge(const Hit& hit)
{
    const auto& face = hit.mShape2Face;
    std::pair nearest{ face[0], face[0] };
    float least = FLT_MAX;
    JPH::Vec3 from = face[face.size() - 1];
    for (const JPH::Vec3 to : face)
    {
        const float along = NearestAlong(from, to, hit.mContactPointOn2);
        const float distance = (from + along * (to - from) - hit.mContactPointOn2).LengthSq();
        if (distance < least)
        {
            least = distance;
            nearest = { along < 1.0f - kAtCorner ? from : to, along > kAtCorner ? to : from };
        }
        from = to;
    }
    return nearest;
}

bool HasCorner(const Hit& hit, JPH::Vec3Arg corner)
{
    return std::ranges::any_of(hit.mShape2Face,
                               [&](JPH::Vec3Arg own) { return own.IsClose(corner, kSameCornerSquared); });
}

// Whether `face` stands up in front of `ground`, as the second wall of a room's corner does of the first.
bool RisesFrom(const Hit& face, const Hit& ground)
{
    const JPH::Vec3 up = NormalOf(ground);
    const float length = up.Length();
    return std::ranges::any_of(face.mShape2Face, [&](JPH::Vec3Arg corner) {
        const JPH::Vec3 reach = corner - ground.mShape2Face[0];
        return up.Dot(reach) > kRise * length * std::max(reach.Length(), 1.0e-3f);
    });
}

// Passes on the hits that are not on a seam: an edge another face of the same body carries on from. The
// backend's InternalEdgeRemovingCollector hides a contact on any edge of a face that is touched, and so
// the second wall of a corner from what slides along the first.
class SeamHidingCollector final : public JPH::CollideShapeCollector
{
public:
    explicit SeamHidingCollector(JPH::CollideShapeCollector& out)
        : JPH::CollideShapeCollector(out)
        , Out(out)
    {
        Touched.reserve(16);
        OnEdges.reserve(16);
    }

    void AddHit(const Hit& hit) override
    {
        if (IsAlongItsFace(hit))
            Pass(hit);
        else
            OnEdges.push_back(hit);
    }

    // Judges the hits on edges, deepest first, once every face that is touched is known.
    void Flush()
    {
        std::ranges::stable_sort(OnEdges, std::ranges::greater{}, &Hit::mPenetrationDepth);
        for (const Hit& hit : OnEdges)
            if (IsOnSeam(hit))
                Touched.push_back(hit);
            else
                Pass(hit);
    }

private:
    void Pass(const Hit& hit)
    {
        Out.SetContext(GetContext());
        Out.AddHit(hit);
        UpdateEarlyOutFraction(Out.GetEarlyOutFraction());
        Touched.push_back(hit);
    }

    [[nodiscard]] bool IsOnSeam(const Hit& hit) const
    {
        const auto isCarriedOn = [&](JPH::Vec3Arg corner) {
            return std::ranges::any_of(Touched, [&](const Hit& other) {
                return other.mSubShapeID1 == hit.mSubShapeID1 && HasCorner(other, corner) && !RisesFrom(hit, other);
            });
        };
        const auto [from, to] = NearestEdge(hit);
        return isCarriedOn(from) && isCarriedOn(to);
    }

    JPH::CollideShapeCollector& Out;
    Hits Touched;
    Hits OnEdges;
};
} // namespace

void CollideWithoutSeams(const JPH::Body& first, const JPH::Body& second, JPH::Mat44Arg firstPlace,
                         JPH::Mat44Arg secondPlace, JPH::CollideShapeSettings& settings,
                         JPH::CollideShapeCollector& out, const JPH::ShapeFilter& filter)
{
    if (!first.GetEnhancedInternalEdgeRemovalWithBody(second))
        return JPH::PhysicsSystem::sDefaultSimCollideBodyVsBody(first, second, firstPlace, secondPlace, settings, out,
                                                                filter);
    settings.mActiveEdgeMode = JPH::EActiveEdgeMode::CollideWithAll;
    SeamHidingCollector seamless(out);
    JPH::CollisionDispatch::sCollideShapeVsShape(first.GetShape(), second.GetShape(), JPH::Vec3::sOne(),
                                                 JPH::Vec3::sOne(), firstPlace, secondPlace, {}, {}, settings,
                                                 seamless, filter);
    seamless.Flush();
}
