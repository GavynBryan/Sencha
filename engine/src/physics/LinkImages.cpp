#include "LinkImages.h"

#include "PhysicsWorldImpl.h"

#include <Jolt/Physics/Body/BodyCreationSettings.h>

#include <algorithm>

namespace
{
bool ReachesBehind(const PhysicsWorldImpl& world, const BodyInOpening& opening)
{
    const JPH::Body* const body = BodyOf(world, opening.Body);
    return body != nullptr && BoxStraddlesAperture(opening.Entry, FromJph(body->GetWorldSpaceBounds()));
}

struct Pose
{
    JPH::RVec3 Position;
    JPH::Quat Rotation;
};

Pose PoseThroughLink(const JPH::Body& body, const Transform3f& mapping)
{
    return { .Position = ToJphR(mapping.TransformPoint(FromJphR(body.GetPosition()))),
             .Rotation = (ToJph(mapping.Rotation) * body.GetRotation()).Normalized() };
}
} // namespace

LinkImages::LinkImages(PhysicsWorldImpl& world)
    : World(world)
{
}

const BodyInOpening* LinkImages::SourceOf(PhysicsBodyId image) const
{
    const auto found = std::ranges::find(Images, image, &Image::Body);
    return found != Images.end() ? &found->Source : nullptr;
}

PhysicsBodyId LinkImages::RealBody(PhysicsBodyId body) const
{
    const BodyInOpening* const source = SourceOf(body);
    return source != nullptr ? source->Body : body;
}

const BodyInOpening* LinkImages::OpeningReachedThroughBy(PhysicsBodyId body) const
{
    const auto found = std::ranges::find(World.InOpenings, body, &BodyInOpening::Body);
    return found != World.InOpenings.end() && ReachesBehind(World, *found) ? &*found : nullptr;
}

void LinkImages::Update()
{
    std::erase_if(Images, [this](const Image& image) {
        const bool isGone = std::ranges::find(World.InOpenings, image.Source.Body, &BodyInOpening::Body)
            == World.InOpenings.end();
        if (isGone)
            Destroy(image);
        return isGone;
    });
    for (const BodyInOpening& opening : World.InOpenings)
        UpdateOf(opening.Body);
}

// One that comes out of the other end is a new image: whoever stood on the last must not take its velocity for theirs.
void LinkImages::UpdateOf(PhysicsBodyId body)
{
    if (World.InOpenings.empty() && Images.empty())
        return;
    const BodyInOpening* const opening = OpeningReachedThroughBy(body);
    const auto held = std::ranges::find(Images, body, [](const Image& image) { return image.Source.Body; });
    if (held != Images.end() && opening != nullptr && held->Source.At == opening->At)
    {
        held->Source = *opening;
        Place(*held);
        return;
    }
    if (held != Images.end())
        RemoveOf(body);
    if (opening == nullptr)
        return;
    if (const std::optional<Image> made = Make(*opening))
        Images.push_back(*made);
}

void LinkImages::RemoveOf(PhysicsBodyId body)
{
    std::erase_if(Images, [&](const Image& image) {
        if (image.Source.Body == body)
            Destroy(image);
        return image.Source.Body == body;
    });
}

void LinkImages::Place(const Image& image)
{
    const JPH::Body& real = *BodyOf(World, image.Source.Body);
    const JPH::BodyID id = ToJph(image.Body);
    JPH::BodyInterface& bodies = World.System.GetBodyInterface();
    if (bodies.GetShape(id) != real.GetShape())
        bodies.SetShape(id, real.GetShape(), false, JPH::EActivation::DontActivate);
    const Pose pose = PoseThroughLink(real, image.Source.Exit.Mapping);
    bodies.SetPositionAndRotationWhenChanged(id, pose.Position, pose.Rotation, JPH::EActivation::DontActivate);
}

// It never wakes, so the step does not move it, and it has no velocity of its own (LinkImageContacts.h).
std::optional<LinkImages::Image> LinkImages::Make(const BodyInOpening& source)
{
    const JPH::Body& real = *BodyOf(World, source.Body);
    const Pose pose = PoseThroughLink(real, source.Exit.Mapping);
    JPH::BodyCreationSettings settings(real.GetShape(), pose.Position, pose.Rotation, JPH::EMotionType::Kinematic,
                                       PhysicsObjectLayers::LinkImage);
    settings.mUserData = real.GetUserData();
    settings.mCollisionGroup = GroupOf(CollisionOf(real.GetCollisionGroup()));
    const JPH::BodyID id =
        World.System.GetBodyInterface().CreateAndAddBody(settings, JPH::EActivation::DontActivate);
    if (id.IsInvalid())
    {
        ++World.CapacityFailures.BodiesRefused;
        return std::nullopt;
    }
    return Image{ .Source = source, .Body = FromJph(id) };
}

void LinkImages::Destroy(const Image& image)
{
    JPH::BodyInterface& bodies = World.System.GetBodyInterface();
    bodies.RemoveBody(ToJph(image.Body));
    bodies.DestroyBody(ToJph(image.Body));
}
