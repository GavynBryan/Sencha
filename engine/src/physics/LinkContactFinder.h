#pragma once

// Internal Jolt-side header: before each step, what sticks out of a link's far end and what moves there
// (docs/physics/rigid-bodies.md, "Contacts through a link").

#include "LinkContact.h"

#include <physics/BodyInOpening.h>

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

struct PhysicsWorldImpl;

class LinkContactFinder
{
public:
    explicit LinkContactFinder(PhysicsWorldImpl& world);

    // For the next step alone.
    void SetBodiesInOpenings(std::span<const BodyInOpening> bodies);
    // Before the body is destroyed. Wakes what it touched through a link.
    void Forget(PhysicsBodyId body);

    // Between them one update of the backend, of one collision step.
    void BeforeStep(float dt, int collisionSteps);
    // Reports what touched, while the contact listener still gathers the step's contacts.
    void AfterStep();

    [[nodiscard]] std::size_t Count() const { return Contacts.size(); }

private:
    // One body in an opening and another that moves where it comes out.
    struct Pair
    {
        const BodyInOpening* Through = nullptr;
        PhysicsBodyId Second{};
        const BodyInOpening* SecondOpening = nullptr; // where the second stands in one
    };

    // A pair, as it moves in one step, where the second body is.
    struct Meeting;
    class PatchCollector;

    struct FoundPatch
    {
        LinkContactPatch Shape;
        JPH::SubShapeID FirstPart;
        JPH::SubShapeID SecondPart;
    };

    struct Contact
    {
        BodyInOpening Through{}; // the first body, and the way it goes
        PhysicsBodyId Second{};
        JPH::SubShapeID FirstPart;
        JPH::SubShapeID SecondPart;
        JPH::Ref<LinkContact> Backend;
        bool Found = false;   // for this step
        bool Stepped = false; // solved in it, so neither slept
    };

    [[nodiscard]] const BodyInOpening* OpeningOf(PhysicsBodyId body) const;
    [[nodiscard]] float FarthestTravel(float dt) const;
    void PairWhatReachesThrough(const BodyInOpening& through, float dt, std::optional<float>& farthest);
    void AddPair(const BodyInOpening& through, PhysicsBodyId second);
    [[nodiscard]] bool MayMeet(const JPH::Body& first, const JPH::Body& second) const;
    void Meet(const Pair& pair, float dt);
    void FindPatches(const Meeting& meeting);
    void CastForPatch(const Meeting& meeting);
    void Hold(const Meeting& meeting, const FoundPatch& patch);
    void KeepAsleep(const Pair& pair);
    void Release(const Contact& contact);
    void ReleaseLost();
    void OrderContacts();
    void SolveCrossedHarder();
    void Report(const Contact& contact) const;

    PhysicsWorldImpl& World;
    std::vector<BodyInOpening> InOpenings;
    std::vector<BodyInOpening> LastInOpenings;
    std::vector<Pair> Pairs;
    std::vector<FoundPatch> Patches;
    std::vector<Contact> Contacts;
    std::vector<PhysicsBodyId> SolvedHarder;
};
