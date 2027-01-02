#pragma once

#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <physics/BodyGroup.h>
#include <physics/BodyInOpening.h>
#include <physics/LocalCollisionSets.h>
#include <physics/PhysicsTypes.h>

#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

class PhysicsWorld;
class World;

// Where one step took the centre of mass of a body near an aperture.
struct BodySweep
{
    EntityId Entity{};
    PhysicsBodyId Body{};
    Vec3d From = Vec3d::Zero();
    Vec3d To = Vec3d::Zero();
    // The centre of mass in the body's own space, unscaled.
    Vec3d LocalCentre = Vec3d::Zero();
    // The aperture whose opening it stands in.
    std::optional<LocalCollisionKey> At{};
    // The aperture it has since been carried out of.
    std::optional<LocalCollisionKey> CameOut{};
};

// Whether the aperture refuses the entity for a reason every machine works out alike.
using BodyApertureClosedFn = bool (*)(const World& world, EntityId entity, LocalCollisionKey aperture);

// Which static collision each dynamic body near an aperture meets, and where each step took it,
// for whoever decides what crosses (docs/physics/local-collision.md, "Who meets a set"). One that is followed
// (physics/BodyFollowing.h) is not decided about here, and has only its image at the far end. Only a
// body that nothing holds where it is has an opening: one on a joint, driven to a place in the world
// or under a parent meets the level. A vehicle's chassis is held by nothing, and a carried body only
// by a target that follows it through links. A group (physics/BodyGroup.h) is one body here, named by its leader.
class BodiesAtApertures
{
public:
    // How near the plane a body stands when it is given the opening, so that one struck in the
    // step finds it open: a 60 Hz tick at 30 m/s.
    static constexpr float Ahead = 0.5f;

    BodiesAtApertures(PhysicsWorld& physics, LocalCollisionSets& sets);

    // The apertures looked at from the next step on. None costs nothing.
    void Watch(std::vector<KeyedAperture> apertures) { Watched = std::move(apertures); }
    [[nodiscard]] bool WatchesAny() const { return !Watched.empty() || !Standing.empty(); }
    // None set, every aperture is open.
    void SetClosedTo(BodyApertureClosedFn closed) { ClosedTo = closed; }

    // After LocalCollisionSets::BuildPending. Puts a body whose opening is gone in front of the
    // plane it stood in.
    void BeforeStep(World& world, float dt);
    void AfterStep();

    // What the last step did, in entity order. Emptied by the next.
    [[nodiscard]] std::span<const BodySweep> Sweeps() const { return Swept; }
    // The aperture whose opening the body stands in; none when it stands in none.
    [[nodiscard]] const KeyedAperture* OpeningOf(EntityId entity) const;
    // The body was carried through a link, out of `exit`, whose opening it stands in even if that
    // lets nothing in.
    void CameOutOf(EntityId entity, const KeyedAperture& exit);
    // Moves the body straight out until its centre is in front of the plane, and takes the part of
    // its velocity that goes into it.
    void HoldInFront(World& world, const BodySweep& body, const ApertureFrame& frame);

    [[nodiscard]] std::uint64_t PutInFront() const { return PutInFront_; }

private:
    // A body in an opening.
    struct Stand
    {
        EntityId Entity{};
        PhysicsBodyId Body{};
        KeyedAperture Aperture{};
        bool CameOut = false;
    };

    struct Candidate
    {
        EntityId Entity{};
        PhysicsBodyId Body{};
        // Held by nothing, so it may stand in an opening.
        bool Free = false;
        bool Followed = false; // physics/BodyFollowing.h
    };

    void Gather(const World& world);
    [[nodiscard]] Vec3d TravelOf(PhysicsBodyId body, float dt) const;
    [[nodiscard]] Aabb3d SweptBoxOf(PhysicsBodyId body, float dt) const;
    [[nodiscard]] LocalCollisionMotion MotionOf(PhysicsBodyId body, float dt) const;
    // How far in front of the plane what is furthest into it ends the step; below zero, past it.
    [[nodiscard]] float DepthAfter(const BodyGroup& group, const ApertureFrame& frame, float dt) const;
    [[nodiscard]] const KeyedAperture* FindWatched(LocalCollisionKey key) const;
    [[nodiscard]] const ApertureFrame* FrameOf(LocalCollisionKey key) const;
    [[nodiscard]] const Stand* FindStand(EntityId entity) const;
    [[nodiscard]] bool IsOpenTo(const World& world, EntityId entity, LocalCollisionKey at) const;
    [[nodiscard]] std::optional<LocalCollisionKey> ApertureFor(const World& world, const Candidate& candidate,
                                                               const LocalCollisionMotion& motion, float dt) const;
    [[nodiscard]] LocalCollisionChoice Choose(const World& world, const Candidate& candidate,
                                              const LocalCollisionMotion& motion, float dt) const;
    [[nodiscard]] bool StillStands(const Stand& stand, const LocalCollisionMotion& motion,
                                   const LocalCollisionChoice& choice) const;
    void AskForReach(const World& world, float dt);
    void NoteInOpening(PhysicsBodyId body, const std::optional<LocalCollisionKey>& aperture);
    void SetStaticCollision(PhysicsBodyId body, const StaticCollisionSource& source);
    void Settle(World& world, const Candidate& candidate, float dt);
    void Leave(World& world, const Candidate& candidate, ApertureFrame frame);
    void MoveOut(World& world, const Candidate& candidate, const ApertureFrame& frame, float distance);

    PhysicsWorld& Physics;
    LocalCollisionSets& Sets;
    BodyApertureClosedFn ClosedTo = nullptr;
    std::vector<KeyedAperture> Watched;
    std::vector<Stand> Standing;
    std::vector<Candidate> Near; // in entity order
    std::vector<PhysicsBodyId> Found;
    std::vector<BodySweep> Swept;
    std::vector<BodyInOpening> InOpenings; // kept so that telling the world allocates nothing
    std::uint64_t PutInFront_ = 0;
};
