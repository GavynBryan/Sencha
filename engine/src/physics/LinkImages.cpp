#include "LinkImages.h"

#include "PhysicsWorldImpl.h"

#include <Jolt/Physics/Body/BodyCreationSettings.h>

#include <algorithm>
#include <span>

namespace
{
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

const BodyInOpening* LinkImages::OpeningOf(PhysicsBodyId body) const
{
    const std::span<const BodyInOpening> listed[] = { World.InOpenings, Characters };
    for (const std::span<const BodyInOpening> openings : listed)
        if (const auto found = std::ranges::find(openings, body, &BodyInOpening::Body); found != openings.end())
            return &*found;
    return nullptr;
}

bool LinkImages::MayBeMetFar(const BodyInOpening& opening) const
{
    const JPH::Body* const body = BodyOf(World, opening.Body);
    return body != nullptr && MayBeMetThrough(opening.Entry, FromJph(body->GetWorldSpaceBounds()));
}

void LinkImages::SetOpeningOfCharacter(PhysicsBodyId body, const KeyedAperture* aperture)
{
    const bool stoodAtOne = std::erase_if(Characters, [&](const BodyInOpening& at) { return at.Body == body; }) > 0;
    if (aperture != nullptr && aperture->Exit && body.IsValid())
        Characters.push_back(
            { .Body = body, .At = aperture->Key, .Entry = aperture->Frame, .Exit = *aperture->Exit });
    else if (!stoodAtOne)
        return;
    UpdateOf(body);
}

void LinkImages::Update()
{
    std::erase_if(Images, [this](const Image& image) {
        const bool isGone = OpeningOf(image.Source.Body) == nullptr;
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
    const BodyInOpening* const listed = OpeningOf(body);
    const BodyInOpening* const opening = listed != nullptr && MayBeMetFar(*listed) ? listed : nullptr;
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

// It never wakes, so the step does not move it, and it has no velocity of its own (CharacterContacts.h).
std::optional<LinkImages::Image> LinkImages::Make(const BodyInOpening& source)
{
    const JPH::Body& real = *BodyOf(World, source.Body);
    const Pose pose = PoseThroughLink(real, source.Exit.Mapping);
    JPH::BodyCreationSettings settings(real.GetShape(), pose.Position, pose.Rotation, JPH::EMotionType::Kinematic,
                                       IsOfCharacter(real.GetObjectLayer()) ? PhysicsObjectLayers::CharacterImage
                                                                            : PhysicsObjectLayers::LinkImage);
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
