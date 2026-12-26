#pragma once

// Internal Jolt-side header: included only by physics .cpp files, never by a
// public engine header. Defines the broad/object layer scheme behind
// CollisionLayer and the three filter interfaces PhysicsSystem::Init requires.

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>

#include <physics/PhysicsTypes.h>

#include <array>
#include <cstdint>

// Object layers: one per CollisionLayer, same ordinal so conversion is a cast, then
// CharacterBody, which a character carries for queries to strike and other characters to meet,
// MovingAtLocalCollision, a Moving body that meets sets in place of Static, LinkImage,
// which characters and queries alone meet, and CharacterImage, which characters alone do (LinkImages.h).
namespace PhysicsObjectLayers
{
    static constexpr JPH::ObjectLayer Static = 0;
    static constexpr JPH::ObjectLayer Moving = 1;
    static constexpr JPH::ObjectLayer Character = 2;
    static constexpr JPH::ObjectLayer Trigger = 3;
    static constexpr JPH::ObjectLayer LocalCollision = 4;
    static constexpr JPH::ObjectLayer CharacterBody = 5;
    static constexpr JPH::ObjectLayer MovingAtLocalCollision = 6;
    static constexpr JPH::ObjectLayer LinkImage = 7;
    static constexpr JPH::ObjectLayer CharacterImage = 8;
    static constexpr JPH::ObjectLayer Count = 9;
}

constexpr bool IsMovingLayer(JPH::ObjectLayer layer)
{
    return layer == PhysicsObjectLayers::Moving || layer == PhysicsObjectLayers::MovingAtLocalCollision;
}

constexpr bool IsImageLayer(JPH::ObjectLayer layer)
{
    return layer == PhysicsObjectLayers::LinkImage || layer == PhysicsObjectLayers::CharacterImage;
}

// Of the body a character carries, or an image of one.
constexpr bool IsOfCharacter(JPH::ObjectLayer layer)
{
    return layer == PhysicsObjectLayers::CharacterBody || layer == PhysicsObjectLayers::CharacterImage;
}

// Of a body that moving bodies pass through, there for characters or queries alone.
constexpr bool IsPassedByMovingBodies(JPH::ObjectLayer layer)
{
    return IsOfCharacter(layer) || IsImageLayer(layer);
}

class MovingLayersOnly final : public JPH::ObjectLayerFilter
{
public:
    bool ShouldCollide(JPH::ObjectLayer layer) const override { return IsMovingLayer(layer); }
};

// Broadphase layers: the two coarse buckets the trees are split into.
namespace PhysicsBroadPhaseLayers
{
    static constexpr JPH::BroadPhaseLayer NonMoving(0);
    static constexpr JPH::BroadPhaseLayer Moving(1);
    static constexpr JPH::uint Count = 2;
}

inline JPH::ObjectLayer ToObjectLayer(CollisionLayer layer)
{
    return static_cast<JPH::ObjectLayer>(layer);
}

constexpr uint32_t LayerBit(JPH::ObjectLayer layer) { return 1u << layer; }

inline constexpr uint32_t kMovingLayerBits =
    LayerBit(PhysicsObjectLayers::Moving) | LayerBit(PhysicsObjectLayers::MovingAtLocalCollision);

// Which object layers each one tests against, by layer. Trigger reports overlaps with the things that can enter it.
// One that is added names here all that it meets.
inline constexpr std::array<uint32_t, PhysicsObjectLayers::Count> kLayersMet = {
    // Static
    LayerBit(PhysicsObjectLayers::Moving) | LayerBit(PhysicsObjectLayers::Character),
    // Moving
    kMovingLayerBits | LayerBit(PhysicsObjectLayers::Static) | LayerBit(PhysicsObjectLayers::Character)
        | LayerBit(PhysicsObjectLayers::Trigger),
    // Character
    kMovingLayerBits | LayerBit(PhysicsObjectLayers::Static) | LayerBit(PhysicsObjectLayers::Trigger)
        | LayerBit(PhysicsObjectLayers::CharacterBody) | LayerBit(PhysicsObjectLayers::LinkImage)
        | LayerBit(PhysicsObjectLayers::CharacterImage),
    // Trigger
    kMovingLayerBits | LayerBit(PhysicsObjectLayers::Character),
    // LocalCollision
    LayerBit(PhysicsObjectLayers::MovingAtLocalCollision),
    // CharacterBody
    LayerBit(PhysicsObjectLayers::Character),
    // MovingAtLocalCollision
    kMovingLayerBits | LayerBit(PhysicsObjectLayers::Character) | LayerBit(PhysicsObjectLayers::Trigger)
        | LayerBit(PhysicsObjectLayers::LocalCollision),
    // LinkImage
    LayerBit(PhysicsObjectLayers::Character),
    // CharacterImage
    LayerBit(PhysicsObjectLayers::Character),
};

constexpr bool LayersPair(JPH::ObjectLayer a, JPH::ObjectLayer b)
{
    return (kLayersMet[a] & LayerBit(b)) != 0;
}

consteval bool LayersPairBothWays()
{
    for (JPH::ObjectLayer a = 0; a < PhysicsObjectLayers::Count; ++a)
        for (JPH::ObjectLayer b = 0; b < PhysicsObjectLayers::Count; ++b)
            if (LayersPair(a, b) != LayersPair(b, a))
                return false;
    return true;
}
static_assert(LayersPairBothWays(), "one layer meets another that does not meet it");

consteval bool OnlyCharactersMeetImages()
{
    for (JPH::ObjectLayer image = 0; image < PhysicsObjectLayers::Count; ++image)
        if (IsImageLayer(image) && kLayersMet[image] != LayerBit(PhysicsObjectLayers::Character))
            return false;
    return true;
}
static_assert(OnlyCharactersMeetImages(), "the solver, the sensors and the wheels of vehicles must not meet one");

class ObjectLayerPairFilterImpl final : public JPH::ObjectLayerPairFilter
{
public:
    bool ShouldCollide(JPH::ObjectLayer a, JPH::ObjectLayer b) const override { return LayersPair(a, b); }
};

struct LayerDefault
{
    JPH::ObjectLayer Layer;
    CollisionFilter Collision;
};

// The channels of each layer's bodies that name no profile. A sensor may move or not, and may be a fluid or not.
inline constexpr LayerDefault kLayerDefaults[] = {
    { PhysicsObjectLayers::Static, kWorldCollision },
    { PhysicsObjectLayers::Moving, kPropCollision },
    { PhysicsObjectLayers::Moving, kPlatformCollision },
    { PhysicsObjectLayers::Character, kCharacterCollision },
    { PhysicsObjectLayers::Trigger, kWorldCollision },
    { PhysicsObjectLayers::Trigger, kPropCollision },
    { PhysicsObjectLayers::Trigger, kPlatformCollision },
    { PhysicsObjectLayers::Trigger, IgnoringDebris(kWorldCollision) },
    { PhysicsObjectLayers::Trigger, IgnoringDebris(kPropCollision) },
    { PhysicsObjectLayers::Trigger, IgnoringDebris(kPlatformCollision) },
    { PhysicsObjectLayers::LocalCollision, kWorldCollision },
    { PhysicsObjectLayers::CharacterBody, kCharacterCollision },
    { PhysicsObjectLayers::MovingAtLocalCollision, kPropCollision },
    { PhysicsObjectLayers::MovingAtLocalCollision, kPlatformCollision },
    { PhysicsObjectLayers::LinkImage, kPropCollision },
    { PhysicsObjectLayers::CharacterImage, kCharacterCollision },
};

constexpr bool IsLayerDefault(JPH::ObjectLayer layer, CollisionFilter collision)
{
    for (const LayerDefault& row : kLayerDefaults)
        if (row.Layer == layer && row.Collision == collision)
            return true;
    return false;
}

consteval bool DefaultsCoverEveryLayer()
{
    for (JPH::ObjectLayer layer = 0; layer < PhysicsObjectLayers::Count; ++layer)
    {
        bool covered = false;
        for (const LayerDefault& row : kLayerDefaults)
            covered |= row.Layer == layer;
        if (!covered)
            return false;
    }
    return true;
}
static_assert(DefaultsCoverEveryLayer(), "a layer without a row here is not checked below");

consteval bool DefaultsMeetWhereLayersPair()
{
    for (const LayerDefault& a : kLayerDefaults)
        for (const LayerDefault& b : kLayerDefaults)
            if (LayersPair(a.Layer, b.Layer) && !FiltersMeet(a.Collision, b.Collision))
                return false;
    return true;
}
static_assert(DefaultsMeetWhereLayersPair(), "two bodies without a pair filter would meet against their channels");

// Maps each object layer to its broadphase bucket. Non-moving things (static
// geometry, triggers) go in one tree, movers in the other.
class BroadPhaseLayerInterfaceImpl final : public JPH::BroadPhaseLayerInterface
{
public:
    JPH::uint GetNumBroadPhaseLayers() const override { return PhysicsBroadPhaseLayers::Count; }

    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override
    {
        switch (layer)
        {
        case PhysicsObjectLayers::Moving:
        case PhysicsObjectLayers::MovingAtLocalCollision:
        case PhysicsObjectLayers::Character:
        case PhysicsObjectLayers::CharacterBody:
        case PhysicsObjectLayers::LinkImage:
        case PhysicsObjectLayers::CharacterImage:
            return PhysicsBroadPhaseLayers::Moving;
        default:
            return PhysicsBroadPhaseLayers::NonMoving;
        }
    }

#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer layer) const override
    {
        return layer == PhysicsBroadPhaseLayers::Moving ? "Moving" : "NonMoving";
    }
#endif
};

// Whether an object layer should test against a broadphase bucket.
class ObjectVsBroadPhaseLayerFilterImpl final : public JPH::ObjectVsBroadPhaseLayerFilter
{
public:
    bool ShouldCollide(JPH::ObjectLayer layer, JPH::BroadPhaseLayer bp) const override
    {
        switch (layer)
        {
        case PhysicsObjectLayers::Static:
        case PhysicsObjectLayers::Trigger:
        case PhysicsObjectLayers::LocalCollision:
            return bp == PhysicsBroadPhaseLayers::Moving;
        case PhysicsObjectLayers::Moving:
        case PhysicsObjectLayers::MovingAtLocalCollision:
        case PhysicsObjectLayers::Character:
            return true;
        default:
            return false;
        }
    }
};
