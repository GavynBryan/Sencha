#include <spatial/acoustic/AcousticVolumes.h>

#include <physics/components/Collider.h>

#include <cmath>

template <typename Component>
bool AcousticVolumes::Placed<Component>::Holds(const Vec3d& position) const
{
    return CollisionShapeHolds(Shape, Turn.Inverse().RotateVector(position - Position));
}

template <typename Component>
void AcousticVolumes::Place(std::vector<Placed<Component>>& into, const Component& component, const Collider& collider,
                            const Transform3f& place)
{
    if (collider.IsTrigger && !collider.Mesh.IsValid())
        into.push_back({ component, ScaledCollisionShape(collider.Shape, place.Scale), place.Position,
                         place.Rotation.Normalized() });
}

void AcousticVolumes::Clear()
{
    Rooms.clear();
    Edges.clear();
}

void AcousticVolumes::Add(const AcousticRoom& room, const Collider& collider, const Transform3f& place)
{
    Place(Rooms, room, collider, place);
}

void AcousticVolumes::Add(const AcousticEdge& edge, const Collider& collider, const Transform3f& place)
{
    Place(Edges, edge, collider, place);
}

const AcousticRoom* AcousticVolumes::RoomAt(const Vec3d& position) const
{
    const Placed<AcousticRoom>* counts = nullptr;
    const auto precedes = [](const Placed<AcousticRoom>& a, const Placed<AcousticRoom>& b) {
        return a.Value.Priority != b.Value.Priority ? a.Value.Priority > b.Value.Priority
                                                  : CollisionShapeVolume(a.Shape) < CollisionShapeVolume(b.Shape);
    };
    for (const Placed<AcousticRoom>& room : Rooms)
        if (room.Holds(position) && (counts == nullptr || precedes(room, *counts)))
            counts = &room;
    return counts != nullptr ? &counts->Value : nullptr;
}

float AcousticVolumes::DecibelsBetween(const Vec3d& a, const Vec3d& b) const
{
    constexpr float kMost = 120.0f;
    float decibels = 0.0f;
    for (const Placed<AcousticEdge>& edge : Edges)
        if (edge.Holds(a) != edge.Holds(b))
            decibels += std::fmin(std::fmax(edge.Value.Decibels, -kMost), kMost);
    return decibels;
}
