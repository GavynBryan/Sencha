#pragma once

#include <memory>

#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <physics/PhysicsTypes.h>

class PhysicsWorld;
class SensorOverlaps;
struct CharacterMoverImpl;
struct KeyedAperture;

//=============================================================================
// CharacterMover
//
// Kinematic capsule character on top of Jolt's CharacterVirtual, behind a
// PIMPL so this header stays backend-free and the move-and-slide behavior is
// testable without graphics or Jolt headers. One per character; collides
// against the shared PhysicsWorld. Position is the capsule center.
//
// The mover collides, slides, applies step and snap policy, and reports what
// it achieved. It owns no velocity: gravity, jumps, and every other
// contribution are composed into the request by the movement pipeline, so a
// character can stand and be driven along any up axis and the same motor
// serves modes that have nothing to do with walking.
//=============================================================================

struct CharacterMoverConfig
{
    float Radius = 0.3f;
    float Height = 1.8f; // total capsule height; clamped to >= 2 * Radius
    float SlopeLimitDegrees = 50.0f;
    float Mass = 70.0f;
    // Newtons: the most it pushes what it walks into with.
    float PushStrength = 100.0f;

    // Maximum ledge the capsule steps over instead of colliding with.
    float StepHeight = 0.35f;

    // How far below the feet a stable surface is still snapped to, which is
    // what keeps a character on the ground over convex breaks instead of
    // launching. Ignored when the request disables snapping.
    float GroundSnapDistance = 0.25f;

    float SkinWidth = 0.02f;

    // Unit. Which way it stands until a request says otherwise.
    Vec3d Up = Vec3d::Up();

    // The entity a query names when it strikes the character's body.
    EntityId Owner{};

    CollisionFilter Collision = kCharacterCollision;
};

enum class CharacterSupportKind : uint8_t
{
    None,
    Stable, // within SlopeLimitDegrees: standable
    Steep,  // under it, but too steep to stand on
};

// One tick of motion for the capsule, in world space. Velocity is the full
// composed velocity, not a planar intent.
struct CharacterMoveRequest
{
    CharacterMoveRequest(const Vec3d& gravity, const Vec3d& upAxis)
        : Gravity(gravity)
        , UpAxis(upAxis)
    {
    }

    // The full composed velocity for this tick, gravity already integrated.
    Vec3d Velocity = Vec3d::Zero();
    Vec3d Gravity;
    Vec3d UpAxis;
    float GravityScale = 1.0f;
    float DeltaSeconds = 0.0f; // of the character's own time
    float TimeScale = 1.0f;    // its own seconds to one of the world's: below one it is slowed

    // Cleared by modes that must leave the ground on purpose (a jump's first
    // tick), which snapping would otherwise cancel.
    bool AllowGroundSnap = true;

    // Cleared where what stands ahead must not be stepped onto.
    bool AllowStairStep = true;

    // The static geometry the capsule meets, for the sweep, the stair step and
    // the floor stick alike: the level's, or a local collision set in its place.
    StaticCollisionSource StaticCollision{};
};

// What the motor found under the capsule after moving. A wall beside it or a
// ceiling above it is not support.
struct CharacterSupportResult
{
    EntityId Surface;
    GameplayTagId SurfaceKind{};
    float SurfaceFriction = kDefaultBodyFriction;
    Vec3d ContactPoint = Vec3d::Zero();
    Vec3d Normal = Vec3d(0.0f, 1.0f, 0.0f);

    // World velocity of the surface at the contact, so a character on a moving
    // platform can be reasoned about in the platform's frame.
    Vec3d Velocity = Vec3d::Zero();

    CharacterSupportKind Kind = CharacterSupportKind::None;

    // The surface is the far side's, which a local collision set put behind its aperture.
    bool OnCarriedGeometry = false;
};

// What actually happened, which is rarely what was asked for: collision and
// sliding change both position and velocity, and so does a body that strikes the
// character.
struct CharacterMoveResult
{
    Vec3d Position = Vec3d::Zero();
    Vec3d Velocity = Vec3d::Zero();
    CharacterSupportResult Support;
};

class CharacterMover
{
public:
    // Metres past its capsule the mover scans for contacts to slide along.
    static constexpr float ContactScanDistance = 0.1f;
    // Metres ahead a stair step looks for a floor flat enough to stand on.
    static constexpr float StairForwardTest = 0.15f;

    CharacterMover(PhysicsWorld& world, const CharacterMoverConfig& config, const Vec3d& position);
    ~CharacterMover();

    CharacterMover(CharacterMover&&) noexcept;
    CharacterMover& operator=(CharacterMover&&) noexcept;
    CharacterMover(const CharacterMover&) = delete;
    CharacterMover& operator=(const CharacterMover&) = delete;

    // Advance one tick against the fully composed velocity, standing along the
    // request's up. Gravity is not integrated here (locomotion already did that);
    // it is passed through for the backend's stair and floor-stick passes, which
    // need its direction.
    [[nodiscard]] CharacterMoveResult Move(const CharacterMoveRequest& request);

    [[nodiscard]] Vec3d GetPosition() const;
    // What queries strike for this character, and other characters meet. It moves with the mover and pushes nothing.
    [[nodiscard]] PhysicsBodyId Body() const;
    void SetPosition(const Vec3d& position);
    // Meets what is about it now, as a move that ended here at `velocity` left it, standing or not. Without this, one
    // that was put somewhere looks as it next moves, by when its ground may have gone on.
    void FindContacts(const Vec3d& velocity, bool stands, const StaticCollisionSource& source);
    // About its centre, through whatever is there. `up` is unit.
    void StandAlong(const Vec3d& up);
    // Whether other characters go through it, as through one who sits.
    void SetAside(bool aside);
    // The aperture it stands at, so that characters who come from the far end meet it; null away from any.
    void StandAtOpening(const KeyedAperture* aperture);
    // About its centre, through whatever is there.
    void SetCapsule(float radius, float halfSegment);
    [[nodiscard]] Vec3d GetVelocity() const;
    void ObserveSensors(EntityId entity, SensorOverlaps& observations);

private:
    std::unique_ptr<CharacterMoverImpl> Impl;
};
