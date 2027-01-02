#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include <ecs/EntityId.h>
#include <math/Mat.h>
#include <math/Quat.h>
#include <math/Vec.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/Plane.h>
#include <physics/BodyGroup.h>
#include <physics/BodyParts.h>
#include <physics/CollisionShape.h>
#include <physics/PhysicsConstraintTypes.h>
#include <physics/PhysicsContacts.h>
#include <physics/PhysicsTypes.h>
#include <physics/VehicleTypes.h>
#include <world/WorldGravity.h>

//=============================================================================
// PhysicsWorld
//=============================================================================

struct BodyInOpening;
struct PhysicsWorldImpl;
class CollisionShapeCache;
class SensorOverlaps;

struct PhysicsWorldConfig
{
    // What bodies fall with until the first SetGravity.
    Vec3d Gravity = ::Gravity{}.Acceleration();

    uint32_t MaxBodies = 10240;
    uint32_t MaxBodyPairs = 16384;
    uint32_t MaxContactConstraints = 8192;

    // Ceiling on the error-closing speed a driven pose constraint commands,
    // beyond the target frame's own velocity. Discrete collision cannot resolve
    // arbitrary closing speeds; the cap keeps large initial error from becoming
    // an immediate tunneling request. A spring is told no more error than it
    // closes on at the cap, so one far off goes no faster than the cap.
    float MaxDriveClosingSpeed = 50.0f;
    float MaxDriveClosingAngularSpeed = 30.0f;
};

// Where one triangle of a static mesh came from: the entity whose body it was read
// from, whether it stands carried through a mapping away from that body, and its surface there.
struct TriangleSource
{
    EntityId Entity{};
    bool Carried = false;
    BodySurface Surface{};

    friend bool operator==(const TriangleSource&, const TriangleSource&) = default;
};

// Three positions per triangle, and one source per triangle.
struct SourcedTriangles
{
    std::vector<Vec3d> Corners;
    std::vector<TriangleSource> Sources;
};

struct BodyDesc
{
    CollisionShape Shape;
    CollisionShapeHandle MeshShape;
    Vec3d Position = Vec3d::Zero();
    Quatf Rotation = Quatf::Identity();
    BodyMotion Motion = BodyMotion::Static;
    // A kinematic body that stands for a loose one another machine simulates (physics/BodyFollowing.h). It is found
    // with the loose ones, and shoves no character: where a blow leaves the character is that machine's to say.
    bool IsFollowed = false;
    CollisionLayer Layer = CollisionLayer::Moving;
    float Mass = 1.0f;
    // Of a dynamic body: where it balances, from its shape's own centre, in the body's space.
    Vec3d CenterOfMassOffset = Vec3d::Zero();
    bool IsTrigger = false;
    uint64_t UserData = 0;

    // Of a dynamic body. It falls against `Up`, which has length one, by `GravityScale` times the World's strength.
    Vec3d Up = Vec3d::Up();
    float GravityScale = 1.0f;
    float LinearDamping = 0.05f;
    float AngularDamping = 0.05f;
    bool StartAsleep = false;
    BodyMotionQuality MotionQuality = kDefaultBodyMotionQuality;
    float MaxSpeed = kDefaultBodyMaxSpeed;
    float Friction = kDefaultBodyFriction;
    float Restitution = kDefaultBodyRestitution;
    // What it is made of. A triangle of a mesh that names its own has that instead.
    GameplayTagId SurfaceKind{};
    // Every solid pair this body is in appears in PhysicsWorld::ContactEvents.
    bool ReportsContacts = false;
    // For a MeshShape from CollisionShapeCache::BuildMesh, one per triangle in the
    // order it was built from: a hit on a triangle reports its source, not UserData.
    std::span<const TriangleSource> TriangleSources{};
    // For a LocalCollision body: the plane its opening lies in, facing out of it. What names the
    // set reaches behind that plane only through the opening, so it passes through what moves
    // there unless that names the set too.
    std::optional<Plane> Opening{};
    // Empty takes DefaultCollisionFilter(Motion), or DefaultSensorFilter of a trigger.
    std::optional<CollisionFilter> Collision{};
};

// A body that impulses do not move (static or kinematic) has zero mass, inverse
// mass and inverse inertia here.
struct BodyMassProperties
{
    float Mass = 0.0f;
    float InverseMass = 0.0f;
    Vec3d CenterOfMass = Vec3d::Zero();
    Mat3d InverseInertia{};
};

// Work the backend refused because a configured capacity ran out.
struct PhysicsCapacityFailures
{
    uint64_t BodiesRefused = 0;
    uint64_t GroupsRefused = 0; // BodyGroup::MaxBodies
    uint64_t OverflowedSteps = 0;

    friend bool operator==(const PhysicsCapacityFailures&, const PhysicsCapacityFailures&) = default;
};

class PhysicsWorld
{
public:
    explicit PhysicsWorld(const PhysicsWorldConfig& config = {});
    ~PhysicsWorld();

    PhysicsWorld(const PhysicsWorld&) = delete;
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;
    PhysicsWorld(PhysicsWorld&&) noexcept;
    PhysicsWorld& operator=(PhysicsWorld&&) noexcept;

    void SetShapeCache(const CollisionShapeCache* cache);

    void Step(float dt, int collisionSteps = 1);
    [[nodiscard]] const PhysicsCapacityFailures& GetCapacityFailures() const;

    // The World's: a body whose up is the World's falls along it, and every other as hard as this along its own down.
    // A different one wakes every sleeping body; the same one does nothing.
    void SetGravity(const Vec3d& acceleration);

    // --- Body interface ------------------------------------------------------
    [[nodiscard]] PhysicsBodyId AddBody(const BodyDesc& desc);
    void RemoveBody(PhysicsBodyId id);

    [[nodiscard]] BodyTransform GetBodyTransform(PhysicsBodyId id) const;
    // Continuous pose change: sensor observation sweeps from the previous sample.
    void SetBodyTransform(PhysicsBodyId id, const Vec3d& position, const Quatf& rotation);
    // Discontinuous relocation: a dynamic body keeps its velocity, a kinematic one
    // stops, the sensor sweep origin resets, and a driven pose that it follows
    // starts its next step with none of the push it had where the body was.
    void TeleportBody(PhysicsBodyId id, const Vec3d& position, const Quatf& rotation);
    // The same for a body and, if it leads a group, for the others with it: they keep their places and how they move
    // as seen from the leader. Only a dynamic leader takes the velocities.
    void TeleportGroup(PhysicsBodyId leader, const BodyTransform& pose, const Vec3d& linearVelocity,
                       const Vec3d& angularVelocity);
    // A kinematic body reaches the pose at the end of the next step of `dt`
    // seconds, at the velocity that covers it. Any other body is set there.
    void MoveKinematicBody(PhysicsBodyId id, const Vec3d& position, const Quatf& rotation, float dt);

    [[nodiscard]] BodyMotionState GetBodyMotion(PhysicsBodyId id) const;
    // A kinematic body for what sweeps against it between two steps, as a replay does. It wakes nothing and no sensor
    // hears of it, so whoever asks puts it back before the next step.
    void StandBodyAt(PhysicsBodyId id, const BodyMotionState& state);

    // A kinematic body for queries to strike, that the step does not collide, that senses nothing and wakes nothing.
    // Characters stop at it only if its channels meet theirs, and a query that leaves characters out leaves it out.
    // Refused, with an assert, for parts FaultOf finds fault with.
    [[nodiscard]] PhysicsBodyId AddBodyOfParts(const BodyOfPartsDesc& desc);
    // The body and every part of it, at once, for the queries from here on. `places` has one for each part, in the
    // body's space and in the order it was made from; a scale scales the part.
    void PlaceBodyOfParts(PhysicsBodyId id, const Vec3d& position, const Quatf& rotation,
                          std::span<const Transform3f> places);

    // From here on the bodies go as one, until the leader is removed. They are live, dynamic, of one UserData and in
    // no group, which is asserted. False for one of more than BodyGroup::MaxBodies, whose bodies each stay on their own.
    bool GroupBodies(const BodyGroup& group);
    // The group the body is in, and of one that is in none, itself alone.
    [[nodiscard]] BodyGroup GroupOfBody(PhysicsBodyId id) const;
    // The groups made, without those of one body that nobody made, in the same order on every machine and run.
    [[nodiscard]] std::size_t BodyGroupCount() const;
    [[nodiscard]] BodyGroup BodyGroupAt(std::size_t index) const;

    [[nodiscard]] Vec3d GetLinearVelocity(PhysicsBodyId id) const;
    void SetLinearVelocity(PhysicsBodyId id, const Vec3d& velocity);

    [[nodiscard]] Vec3d GetAngularVelocity(PhysicsBodyId id) const;
    void SetAngularVelocity(PhysicsBodyId id, const Vec3d& velocity);

    // As in BodyDesc. A change wakes nothing.
    void SetBodyGravity(PhysicsBodyId id, float scale, const Vec3d& up);
    [[nodiscard]] float GetGravityScale(PhysicsBodyId id) const;
    [[nodiscard]] Vec3d GetUp(PhysicsBodyId id) const;
    // In m/s^2, from the World's strength and the body's scale and up. Zero for one that is not dynamic.
    [[nodiscard]] Vec3d GetFallAcceleration(PhysicsBodyId id) const;
    // How many bodies have an up that is not the World's. Each of them costs a little in every step.
    [[nodiscard]] uint32_t OwnUpCount() const;

    [[nodiscard]] bool IsBodyActive(PhysicsBodyId id) const;
    void WakeBody(PhysicsBodyId id);
    // Every body in the box or just beside it.
    void WakeBodiesNear(const Aabb3d& box);

    // World space. Each wakes a dynamic body and does nothing to any other.
    void ApplyImpulse(PhysicsBodyId id, const Vec3d& impulse);
    void ApplyImpulseAt(PhysicsBodyId id, const Vec3d& impulse, const Vec3d& worldPoint);
    void ApplyAngularImpulse(PhysicsBodyId id, const Vec3d& angularImpulse);
    // What the fluid does to the body in the `dt` seconds of the next step: lifts the part of it
    // that is under, slows it and carries it. Nothing to a body that is asleep or not dynamic.
    void ApplyBuoyancy(PhysicsBodyId id, const FluidMedium& fluid, float buoyancy, float dt);

    // In world space, at the body's current pose.
    [[nodiscard]] BodyMassProperties GetMassProperties(PhysicsBodyId id) const;
    // Around its shape in the body's own space, unturned. Empty for a body not in the world.
    [[nodiscard]] Aabb3d GetLocalBounds(PhysicsBodyId id) const;
    // GetLocalBounds, and for a chassis its wheels as far down as their suspension lets them.
    [[nodiscard]] Aabb3d GetLocalReach(PhysicsBodyId id) const;
    // Around its shape as it stands in the world. Empty for a body not in the world.
    [[nodiscard]] Aabb3d GetWorldBounds(PhysicsBodyId id) const;
    // Whether the two shapes are `distance` apart or nearer, whatever lets them pass through
    // each other. False when either is not in the world.
    [[nodiscard]] bool AreWithin(PhysicsBodyId a, PhysicsBodyId b, float distance) const;

    // Swept acts on dynamic bodies only; a static body keeps no motion quality.
    void SetMotionQuality(PhysicsBodyId id, BodyMotionQuality quality);
    [[nodiscard]] BodyMotionQuality GetMotionQuality(PhysicsBodyId id) const;
    void SetFriction(PhysicsBodyId id, float friction);
    [[nodiscard]] float GetFriction(PhysicsBodyId id) const;
    void SetRestitution(PhysicsBodyId id, float restitution);
    [[nodiscard]] float GetRestitution(PhysicsBodyId id) const;

    // --- Contacts ------------------------------------------------------------
    void SetReportsContacts(PhysicsBodyId id, bool reports);
    [[nodiscard]] bool ReportsContacts(PhysicsBodyId id) const;
    // What the last step found, one event per pair of bodies of which either
    // reports, in entity order. Valid until the next step.
    [[nodiscard]] std::span<const ContactEvent> ContactEvents() const;
    // What bodies did to the characters that moved since the last step, in the order they moved. Valid until the next
    // step or move. A character that moves again to replay a tick may be struck again.
    [[nodiscard]] std::span<const CharacterBlow> CharacterBlows() const;
    // One per world: setting another replaces it, and an empty one accepts every
    // contact. Contacts already accepted stand until their bodies move or wake.
    void SetContactPredicate(ContactPredicate predicate);

    // The two pass through each other from the next step on, with no contact event and
    // nothing asked of the predicate, until whoever excluded them includes them again or
    // either is removed. A change wakes both. Sensors and queries still find them; a character
    // mover passes through what its own body (CharacterMover::Body) is excluded from.
    void ExcludePair(PhysicsBodyId a, PhysicsBodyId b, PairExclusion by = PairExclusion::Asked);
    void IncludePair(PhysicsBodyId a, PhysicsBodyId b, PairExclusion by = PairExclusion::Asked);
    [[nodiscard]] bool IsPairExcluded(PhysicsBodyId a, PhysicsBodyId b) const;

    // The static geometry a body of the Moving layer meets from the next step on; no other
    // body has a choice. A change wakes it. When its set is removed it meets no static
    // geometry until given another (docs/physics/rigid-bodies.md, "Static collision").
    void SetBodyStaticCollision(PhysicsBodyId id, StaticCollisionSource source);
    [[nodiscard]] StaticCollisionSource GetBodyStaticCollision(PhysicsBodyId id) const;

    // The bodies that may reach through a link in the next step, until told again. What sticks out of the
    // far end meets what moves there (docs/physics/rigid-bodies.md, "Contacts through a link"), characters
    // and queries.
    void SetBodiesInOpenings(std::span<const BodyInOpening> bodies);
    // The body has been put where its link leads, so that it now sticks out of the end it went in by.
    void BodyCameThrough(PhysicsBodyId id);
    // The patches of contact through links in the last step, those of sleeping bodies included.
    [[nodiscard]] uint32_t LinkContactCount() const;
    // The images at the far ends of links now: of bodies and of characters. Not in BodyCount.
    [[nodiscard]] uint32_t LinkImageCount() const;

    // On no channel for a body not in the world.
    [[nodiscard]] CollisionFilter GetCollisionFilter(PhysicsBodyId id) const;
    // From the next step or query on. A change wakes the body and what rests on it. On CharacterMover::Body it is what
    // the character's own movement meets too.
    void SetCollisionFilter(PhysicsBodyId id, CollisionFilter collision);
    // The bodies whose pairs the step asks about, past their layers.
    [[nodiscard]] uint32_t PairFilterCount() const;

    // BodyDesc::IsFollowed, as the body was made with.
    [[nodiscard]] bool IsFollowed(PhysicsBodyId id) const;

    // The dynamic and the followed bodies, asleep or awake, whose bounds meet the world box `box`, appended to `out`.
    void CollectLooseBodies(const Aabb3d& box, std::vector<PhysicsBodyId>& out);

    [[nodiscard]] uint64_t GetUserData(PhysicsBodyId id) const;

    // The triangles of every solid static body's shape that may meet the world
    // box `box`, as offsets from `origin`, each with its body's entity, appended
    // to `out`. An origin near the box keeps what storing them far from the
    // world's origin would round away. Whole triangles: some reach outside the
    // box. Local collision sets are not read.
    void CollectStaticTriangles(const Aabb3d& box, const Vec3d& origin, SourcedTriangles& out) const;
    // Limit on the boxes TakeStaticChanges holds between two takes; past it a
    // change is merged into the last box, which only ever makes the log coarser.
    static constexpr std::size_t MaxStaticChangeBoxes = 1024;
    // While tracking, the world box of every solid static body made or removed is
    // kept until taken, so what reads static collision can tell what moved under it.
    void TrackStaticChanges(bool track);
    [[nodiscard]] std::vector<Aabb3d> TakeStaticChanges();
    [[nodiscard]] uint32_t BodyCount() const;
    [[nodiscard]] uint32_t SensorCount() const;
    void ObserveSensors(SensorOverlaps& observations);

    // --- Constraints ---------------------------------------------------------
    // Removing a body removes the constraints it is in.
    void RemoveConstraint(PhysicsConstraintId id);
    [[nodiscard]] bool IsConstraintValid(PhysicsConstraintId id) const;
    // Whether a joint or a driven pose holds the body, or another of its group, where it is in the world. A joint
    // between two of the group does not, nor a chassis's own wheels, nor a driven pose whose target follows it
    // through links.
    [[nodiscard]] bool IsHeld(PhysicsBodyId id) const;

    // Joints. Making or removing one wakes both bodies, which still collide unless the pair
    // is excluded (docs/physics/rigid-bodies.md, "Joints").
    [[nodiscard]] PhysicsConstraintId AddFixedConstraint(const FixedConstraintDesc& desc);
    [[nodiscard]] PhysicsConstraintId AddBallConstraint(const BallConstraintDesc& desc);
    [[nodiscard]] PhysicsConstraintId AddHingeConstraint(const HingeConstraintDesc& desc);
    [[nodiscard]] PhysicsConstraintId AddDistanceConstraint(const DistanceConstraintDesc& desc);
    [[nodiscard]] PhysicsConstraintId AddSliderConstraint(const SliderConstraintDesc& desc);
    [[nodiscard]] PhysicsConstraintId AddSwingTwistConstraint(const SwingTwistConstraintDesc& desc);
    [[nodiscard]] PhysicsConstraintId AddPulleyConstraint(const PulleyConstraintDesc& desc);
    // Whether a joint may tie these two ends: different ones, each the world or a live body,
    // and at least one of them dynamic.
    [[nodiscard]] bool CanJoin(const JointEnd& a, const JointEnd& b) const;

    // On a hinge or a slider; ignored on any other constraint. A different motor wakes both
    // bodies; the same one does nothing.
    void SetJointMotor(PhysicsConstraintId id, const JointMotor& motor);
    // A hinge's angle, within half a turn either way, or how far a slider has moved. Zero
    // for any other constraint.
    [[nodiscard]] float GetJointPosition(PhysicsConstraintId id) const;
    // Solves the constraints listed, among themselves, in the order listed. Each takes a place one of
    // them held, so those not listed keep theirs. Each kind is ordered among itself: vehicles are always
    // solved before every joint and driven poses after, listed with them or not. Wakes nothing.
    void OrderConstraints(std::span<const PhysicsConstraintId> constraints);
    // The joints the last step broke, in the order they are solved. Valid until the next step.
    [[nodiscard]] std::span<const BrokenConstraint> BrokenConstraints() const;

    // Vehicles (docs/physics/vehicles.md). RemoveConstraint takes one off its chassis. Refused, with an
    // assert, for a chassis that cannot carry one and a description FaultOf finds fault with.
    [[nodiscard]] PhysicsConstraintId AddWheeledVehicle(const WheeledVehicleDesc& desc);
    [[nodiscard]] PhysicsConstraintId AddTrackedVehicle(const TrackedVehicleDesc& desc);
    // A live dynamic body that is no vehicle's chassis yet.
    [[nodiscard]] bool CanCarryVehicle(PhysicsBodyId chassis) const;
    // What it is driven with from the next step on, until given others. The only way one is driven.
    // Different ones wake it; the same ones do nothing, so it can be parked with its handbrake on.
    void ApplyVehicleControls(PhysicsConstraintId id, const VehicleControls& controls);
    // With the chassis's pose and velocities and the same controls, all that its next step starts from.
    [[nodiscard]] SavedVehicleState SaveVehicleState(PhysicsConstraintId id) const;
    // False, with nothing changed, for a state that this vehicle could not have been in. Wakes it.
    bool RestoreVehicleState(PhysicsConstraintId id, const SavedVehicleState& state);
    [[nodiscard]] VehicleReading ReadVehicle(PhysicsConstraintId id) const;

    // Refused, with an assert, for a follower that is not a live dynamic body, a spring without a
    // frequency above zero, and a limit below zero. Adding one wakes the follower, and each step
    // it is given a target for wakes it again before it begins. Removing it wakes it once more.
    // Targets are refreshed for every live driven pose constraint before each step. An
    // unrefreshed constraint is an orchestration bug: debug builds assert;
    // release builds let go for that step and count the miss.
    [[nodiscard]] PhysicsConstraintId AddDrivenPoseConstraint(const DrivenPoseConstraintDesc& desc);

    void SetDrivenPoseTarget(PhysicsConstraintId id, const DrivenPoseTarget& target);
    [[nodiscard]] PhysicsConstraintTelemetry GetConstraintTelemetry(PhysicsConstraintId id) const;

    [[nodiscard]] uint32_t ConstraintCount() const;
    [[nodiscard]] uint64_t StaleRefreshCount() const;

    [[nodiscard]] PhysicsWorldImpl& Internal() { return *Impl; }
    [[nodiscard]] const PhysicsWorldImpl& Internal() const { return *Impl; }

private:
    void DriveConstraints(float dt);
    void ObserveBodySensors(PhysicsBodyId body, Vec3d& previousPosition,
                            SensorOverlaps& observations) const;

    std::unique_ptr<PhysicsWorldImpl> Impl;
    const CollisionShapeCache* ShapeCache = nullptr;
};
