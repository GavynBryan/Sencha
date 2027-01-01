#pragma once

// Internal Jolt-side header. The simulation's one contact listener: it asks the
// caller's predicate about each contact, gathers what reporting bodies touch, and
// keeps a bounce from gaining by a gravity the backend does not know of.

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Collision/ContactListener.h>

#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include <physics/PhysicsContacts.h>

struct PhysicsWorldImpl;

// The parts of two bodies that meet, and where. The normal is unit length, from the first to the second.
struct ContactParts
{
    const JPH::Body& Body1;
    JPH::SubShapeID Part1;
    const JPH::Body& Body2;
    JPH::SubShapeID Part2;
    JPH::RVec3 Point;
    JPH::Vec3 Normal;
};

struct ContactStrength
{
    // Not merely within the distance the backend looks ahead.
    bool Touches = false;
    float Impulse = 0.0f;
};

class BodyContactListener final : public JPH::ContactListener
{
public:
    explicit BodyContactListener(const PhysicsWorldImpl& world);

    void SetReports(PhysicsBodyId body, bool reports);
    [[nodiscard]] bool Reports(PhysicsBodyId body) const;
    [[nodiscard]] bool ReportsEither(const JPH::Body& body1, const JPH::Body& body2) const;
    void SetPredicate(ContactPredicate predicate) { Predicate = std::move(predicate); }

    void BeginStep(float collisionStepSeconds);
    void EndStep();
    [[nodiscard]] std::span<const ContactEvent> Events() const { return Published; }
    // Whether the caller's predicate lets them meet there.
    [[nodiscard]] bool Allows(const ContactParts& parts) const;
    // Between BeginStep and EndStep: a contact of this step, for a pair that reports.
    void Record(const ContactParts& parts, const ContactStrength& strength);

    JPH::ValidateResult OnContactValidate(const JPH::Body& body1, const JPH::Body& body2, JPH::RVec3Arg baseOffset,
                                          const JPH::CollideShapeResult& result) override;
    void OnContactAdded(const JPH::Body& body1, const JPH::Body& body2, const JPH::ContactManifold& manifold,
                        JPH::ContactSettings& settings) override;
    void OnContactPersisted(const JPH::Body& body1, const JPH::Body& body2, const JPH::ContactManifold& manifold,
                            JPH::ContactSettings& settings) override;

private:
    struct PairContact
    {
        PhysicsBodyId LowerBody;
        PhysicsBodyId HigherBody;
        BodyContact Contact;
        float Impulse = 0.0f;
        bool Touches = false;
        // False while neither body is awake, when the backend looks for no contacts.
        bool EndsUnlessSeen = true;
    };

    void Gather(const JPH::Body& body1, const JPH::Body& body2, const JPH::ContactManifold& manifold,
                const JPH::ContactSettings& settings);
    void TakeGravityOutOfBounce(const JPH::Body& body1, const JPH::Body& body2, const JPH::ContactManifold& manifold,
                                JPH::ContactSettings& settings) const;
    void KeepStrongestOfEachPair();
    [[nodiscard]] static bool SamePair(const PairContact& a, const PairContact& b);
    [[nodiscard]] static bool PairPrecedes(const PairContact& a, const PairContact& b);

    const PhysicsWorldImpl& World;
    ContactPredicate Predicate;
    // By body index; holds the body's whole id, so a reused index reports nothing.
    std::vector<PhysicsBodyId> Reporting;
    std::vector<PairContact> Seen;
    std::vector<PairContact> Touching;
    std::vector<PairContact> NextTouching;
    std::vector<ContactEvent> Published;
    float StepSeconds = 0.0f;
};
