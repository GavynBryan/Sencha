#include <physics/BodyParts.h>

#include "JoltStartup.h"
#include "PhysicsWorldImpl.h"

#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLock.h>

#include <algorithm>
#include <cassert>
#include <utility>

BodyPartsFault FaultOf(std::span<const BodyPart> parts)
{
    if (parts.empty())
        return BodyPartsFault::NoParts;
    if (parts.size() > kMostBodyParts)
        return BodyPartsFault::TooManyParts;
    EnsureJoltRegistered();
    const bool allMade = std::ranges::all_of(parts, [](const BodyPart& part) { return BuildShape(part.Shape) != nullptr; });
    return allMade ? BodyPartsFault::None : BodyPartsFault::Shape;
}

std::string_view DescribeBodyPartsFault(BodyPartsFault fault)
{
    static_assert(kMostBodyParts == 64, "the sentence below says how many");
    switch (fault)
    {
    case BodyPartsFault::None: return "";
    case BodyPartsFault::NoParts: return "it has no parts";
    case BodyPartsFault::TooManyParts: return "it has more than 64 parts";
    case BodyPartsFault::Shape: return "a part has a shape with no size";
    }
    return "";
}

PhysicsBodyId PhysicsWorld::AddBodyOfParts(const BodyOfPartsDesc& desc)
{
    if (FaultOf(desc.Parts) != BodyPartsFault::None)
    {
        assert(false && "A body of parts needs 1 to 64 parts, each with a size");
        return PhysicsBodyId{};
    }
    PosedParts parts(desc.Parts);
    JPH::BodyCreationSettings settings(&parts.Shape(), ToJphR(desc.Position), ToJph(desc.Rotation),
                                       JPH::EMotionType::Kinematic, PhysicsObjectLayers::CharacterBody);
    settings.mUserData = desc.UserData;
    settings.mCollisionGroup = GroupOf(desc.Collision);
    const PhysicsBodyId id = Impl->CreateBody(settings, JPH::EActivation::DontActivate);
    if (id.IsValid())
        Impl->PartsOfBodies.emplace(id, std::move(parts));
    return id;
}

void PhysicsWorld::PlaceBodyOfParts(PhysicsBodyId id, const Vec3d& position, const Quatf& rotation,
                                    std::span<const Transform3f> places)
{
    const auto parts = Impl->PartsOfBodies.find(id);
    if (parts == Impl->PartsOfBodies.end() || places.size() != parts->second.Count())
    {
        assert(false && "PlaceBodyOfParts needs a body made of parts and a place for each");
        return;
    }
    {
        const JPH::BodyLockWrite lock(Impl->System.GetBodyLockInterface(), ToJph(id));
        parts->second.Place(places);
    }
    // Reads the bounds of the parts as they now are, even where the body itself stays.
    Impl->System.GetBodyInterface().SetPositionAndRotation(ToJph(id), ToJphR(position), ToJph(rotation),
                                                           JPH::EActivation::DontActivate);
}
