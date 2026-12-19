#include <physics/JointBinding.h>

#include "EntityPose.h"

#include <core/logging/Logger.h>
#include <ecs/EntityText.h>
#include <ecs/Query.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <physics/AuthoredJoint.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>
#include <physics/components/PhysicsBodyLink.h>
#include <world/identity/PersistentIdComponent.h>

#include <algorithm>
#include <string>
#include <tuple>
#include <utility>
#include <variant>

namespace
{
struct EndNow
{
    // Neither the world nor here leaves `Tied` with no body.
    JointEnd Tied{};
    EntityId Entity{};

    [[nodiscard]] bool IsHere() const { return Tied.IsWorld || Tied.Body.IsValid(); }
    friend bool operator==(const EndNow& a, const EndNow& b)
    {
        return a.Tied.IsWorld == b.Tied.IsWorld && a.Tied.Body == b.Tied.Body && a.Entity == b.Entity;
    }
};

EndNow FindEnd(const World& world, const PersistableRef& end)
{
    if (IsWorldEnd(end))
        return { .Tied = JointEnd::World() };
    const EntityId entity = ResolvePersistableRef(world, end);
    const PhysicsBodyLink* link = entity.IsValid() ? world.TryGet<PhysicsBodyLink>(entity) : nullptr;
    return link != nullptr ? EndNow{ .Tied = link->Body, .Entity = entity } : EndNow{};
}

JointEndNow PlacedNow(const World& world, const EndNow& end)
{
    return { end.Tied, end.Tied.IsWorld ? Vec3d::One() : PlaceOf(world, end.Entity).Scale };
}

std::uint64_t PairKey(PhysicsBodyId a, PhysicsBodyId b)
{
    const auto [low, high] = std::minmax(a.Value, b.Value);
    return (static_cast<std::uint64_t>(high) << 32) | low;
}

PhysicsConstraintId Add(PhysicsWorld& simulation, const FixedConstraintDesc& desc)
{
    return simulation.AddFixedConstraint(desc);
}
PhysicsConstraintId Add(PhysicsWorld& simulation, const BallConstraintDesc& desc)
{
    return simulation.AddBallConstraint(desc);
}
PhysicsConstraintId Add(PhysicsWorld& simulation, const HingeConstraintDesc& desc)
{
    return simulation.AddHingeConstraint(desc);
}
PhysicsConstraintId Add(PhysicsWorld& simulation, const DistanceConstraintDesc& desc)
{
    return simulation.AddDistanceConstraint(desc);
}
PhysicsConstraintId Add(PhysicsWorld& simulation, const SliderConstraintDesc& desc)
{
    return simulation.AddSliderConstraint(desc);
}
PhysicsConstraintId Add(PhysicsWorld& simulation, const SwingTwistConstraintDesc& desc)
{
    return simulation.AddSwingTwistConstraint(desc);
}
PhysicsConstraintId Add(PhysicsWorld& simulation, const PulleyConstraintDesc& desc)
{
    return simulation.AddPulleyConstraint(desc);
}

bool OnlyTheMotorDiffers(PhysicsJoint before, const PhysicsJoint& after)
{
    before.MotorMode = after.MotorMode;
    before.MotorTarget = after.MotorTarget;
    before.MotorMaxForce = after.MotorMaxForce;
    before.MotorAcceleration = after.MotorAcceleration;
    return before == after;
}
} // namespace

struct JointBinding::Ends
{
    EndNow A;
    EndNow B;

    [[nodiscard]] bool AreHere() const { return A.IsHere() && B.IsHere(); }
    friend bool operator==(const Ends&, const Ends&) = default;
};

namespace
{
// Works out what the component does not keep yet, from where it and its ends stand now.
// An end it was given since it was last seen is measured afresh.
PhysicsJoint WithKeptPoses(const World& world, EntityId entity, PhysicsJoint joint, const PhysicsJoint* before,
                           const EndNow& endA, const EndNow& endB)
{
    if (!joint.Placed.Known)
    {
        const BodyTransform at = ReadPose(world, entity);
        joint.Placed = KeepPose(at.Position, at.Rotation);
    }
    const auto keep = [&](const EndNow& end, bool isAnother, KeptPose& within) {
        if (isAnother)
            within = {};
        if (within.Known || !end.Entity.IsValid())
            return;
        const BodyTransform at = ReadPose(world, end.Entity);
        within = PoseWithin(joint.Placed, at.Position, at.Rotation);
    };
    keep(endA, before != nullptr && before->A != joint.A, joint.InA);
    keep(endB, before != nullptr && before->B != joint.B, joint.InB);
    return joint;
}
} // namespace

// What the component and its ends were when last examined, and what was made of them.
struct JointBinding::Record
{
    EntityId Entity;
    PhysicsJoint Seen{};
    Ends SeenEnds{};
    PhysicsConstraintId Constraint{};
    bool IsHeldApart = false;
    bool IsNew = true;
    JointFault Fault = JointFault::None;
};

struct JointBinding::SceneState
{
    explicit SceneState(World& world)
        : Joints(world)
        , Changes(world)
    {
    }

    Query<With<PhysicsJoint>> Joints;
    Query<Changed<PhysicsJoint>> Changes;
    StoragePartitionSet Partitions;
    std::uint64_t StructuralVersion = 0;
    std::uint64_t BodySet = 0;
    std::uint32_t LastFrame = 0;
    bool Reconciled = false;
};

JointBinding::JointBinding(PhysicsWorld& world)
    : Simulation(&world)
{
}

JointBinding::~JointBinding()
{
    for (Record& record : Records)
        Release(record);
}

void JointBinding::SyncToPhysics(World& world, const StoragePartitionSet& partitions, std::uint64_t bodySet)
{
    BrokenLast.clear();
    if (!world.IsRegistered<PhysicsJoint>() || !world.IsRegistered<PhysicsBodyLink>())
        return;
    if (State == nullptr)
        State = std::make_unique<SceneState>(world);

    // A joint comes or goes with a structural change of a partition that steps, and an end's body is
    // made or removed with the set of bodies. Neither says which joint it touches.
    const std::uint64_t version = world.StructuralVersion(partitions);
    const bool bodiesChanged = State->BodySet != bodySet;
    const bool structural = !State->Reconciled || State->StructuralVersion != version
        || !(State->Partitions == partitions);
    if (structural || bodiesChanged)
    {
        ExamineStructural(world, partitions, bodySet);
        State->Partitions = partitions;
        State->BodySet = bodySet;
        // Re-read, as naming an end adds a component.
        State->StructuralVersion = world.StructuralVersion(partitions);
        State->Reconciled = true;
    }
    else if (!Records.empty())
        ExamineChanged(world, partitions);
    if (std::exchange(MadeSome, false))
        OrderBySaveIdentity(world);
    State->LastFrame = world.CurrentFrame();
}

void JointBinding::RefreshPresent(const StoragePartitionSet& partitions)
{
    Present.clear();
    State->Joints.ForEachChunkIn(partitions, [&](auto& view) {
        for (std::uint32_t row = 0; row < view.Count(); ++row)
            Present.push_back(view.Entity(row));
    });
    if (Present.empty() && Records.empty())
        return;
    std::ranges::sort(Present);

    std::erase_if(Records, [&](Record& record) {
        if (std::ranges::binary_search(Present, record.Entity))
            return false;
        Release(record);
        return true;
    });
    const std::size_t known = Records.size();
    std::vector<Record> arrived;
    for (const EntityId entity : Present)
        if (!std::ranges::binary_search(Records, entity, {}, &Record::Entity))
            arrived.push_back(Record{ .Entity = entity });
    Records.insert(Records.end(), arrived.begin(), arrived.end());
    std::ranges::inplace_merge(Records, Records.begin() + static_cast<std::ptrdiff_t>(known), {}, &Record::Entity);
}

void JointBinding::CollectChanged(const StoragePartitionSet& partitions)
{
    Touched.clear();
    // What was written in the frame of the last sync may have been written after it.
    const std::uint32_t reference = State->LastFrame > 0 ? State->LastFrame - 1 : 0;
    State->Changes.ForEachChunkIn(
        partitions,
        [&](auto& view) {
            for (std::uint32_t row = 0; row < view.Count(); ++row)
                Touched.push_back(view.Entity(row));
        },
        reference);
    std::ranges::sort(Touched);
}

void JointBinding::ExamineStructural(World& world, const StoragePartitionSet& partitions, std::uint64_t bodySet)
{
    const bool bodiesChanged = State->BodySet != bodySet;
    RefreshPresent(partitions);
    if (Records.empty())
        return;
    CollectChanged(partitions);
    for (Record& record : Records)
        if (bodiesChanged || record.IsNew || !record.SeenEnds.AreHere()
            || std::ranges::binary_search(Touched, record.Entity))
            Examine(world, record);
}

void JointBinding::ExamineChanged(World& world, const StoragePartitionSet& partitions)
{
    CollectChanged(partitions);
    for (const EntityId entity : Touched)
        if (const std::size_t index = IndexOf(entity); index < Records.size())
            Examine(world, Records[index]);
}

// An end given only as an entity would be saved as the world. It is named while the entity is here.
void JointBinding::NameEnds(World& world, EntityId joint)
{
    for (PersistableRef PhysicsJoint::* member : { &PhysicsJoint::A, &PhysicsJoint::B })
    {
        const PersistableRef end = std::as_const(world).TryGet<PhysicsJoint>(joint)->*member;
        if (end.Target.IsValid() || !world.IsAlive(end.Entity))
            continue;
        const PersistableRef named = MakePersistableRef(world, end.Entity);
        if (named.Target.IsValid())
            (world.TryGet<PhysicsJoint>(joint)->*member).Target = named.Target;
    }
}

void JointBinding::Examine(World& world, Record& record)
{
    ++ExaminedCount;
    NameEnds(world, record.Entity);
    const World& reader = world;
    const PhysicsJoint& joint = *reader.TryGet<PhysicsJoint>(record.Entity);
    const Ends ends{ FindEnd(reader, joint.A), FindEnd(reader, joint.B) };
    const bool sameEnds = !record.IsNew && record.SeenEnds == ends;
    if (sameEnds && record.Seen == joint)
        return;
    if (sameEnds && record.Constraint.IsValid() && OnlyTheMotorDiffers(record.Seen, joint)
        && ::FaultOf(MotorOf(joint)) == JointFault::None)
    {
        Simulation->SetJointMotor(record.Constraint, MotorOf(joint));
        record.Seen = joint;
        return;
    }

    const PhysicsJoint* before = record.IsNew ? nullptr : &record.Seen;
    PhysicsJoint kept = WithKeptPoses(reader, record.Entity, joint, before, ends.A, ends.B);
    Release(record);
    if (kept.Broken && !kept.BreakTold)
        BrokenLast.push_back(record.Entity);
    kept.BreakTold = kept.Broken;
    record.IsNew = false;
    record.SeenEnds = ends;
    record.Seen = kept;
    if (kept != joint)
        *world.TryGet<PhysicsJoint>(record.Entity) = kept;
    if (ends.AreHere() && !kept.Broken)
        Make(reader, record);
}

void JointBinding::Make(const World& world, Record& record)
{
    const Ends& ends = record.SeenEnds;
    JointDesc desc = DescribeJoint(record.Seen, PlacedNow(world, ends.A), PlacedNow(world, ends.B),
                                   PlaceOf(world, record.Entity).Scale);
    const JointFault fault =
        Simulation->CanJoin(ends.A.Tied, ends.B.Tied) ? ::FaultOf(desc) : JointFault::Ends;
    if (fault != JointFault::None)
    {
        Refuse(world, record, fault);
        return;
    }
    record.Fault = JointFault::None;
    record.Constraint = std::visit(
        [&](auto& kind) {
            kind.UserData = PackEntity(record.Entity);
            return Add(*Simulation, kind);
        },
        desc);
    MadeSome = true;
    if (!record.Seen.EndsCollide)
        HoldApart(record);
}

void JointBinding::Refuse(const World& world, Record& record, JointFault fault)
{
    if (record.Fault == fault)
        return;
    record.Fault = fault;
    if (Log == nullptr)
        return;
    std::string name;
    if (const PersistentEntityId id = PersistableRefOf(world, record.Entity).Target; id.IsValid())
        name = PersistentEntityIdToString(id);
    else
        AppendEntityText(name, record.Entity);
    Log->Error("Joint {} is not made. {}", name, DescribeJointFault(fault));
}

void JointBinding::HoldApart(Record& record)
{
    const Ends& ends = record.SeenEnds;
    if (ends.A.Tied.IsWorld || ends.B.Tied.IsWorld)
        return;
    record.IsHeldApart = true;
    if (++HeldApart[PairKey(ends.A.Tied.Body, ends.B.Tied.Body)] == 1)
        Simulation->ExcludePair(ends.A.Tied.Body, ends.B.Tied.Body, PairExclusion::Joined);
}

void JointBinding::Release(Record& record)
{
    Simulation->RemoveConstraint(record.Constraint);
    record.Constraint = {};
    if (!std::exchange(record.IsHeldApart, false))
        return;
    const PhysicsBodyId a = record.SeenEnds.A.Tied.Body;
    const PhysicsBodyId b = record.SeenEnds.B.Tied.Body;
    const auto held = HeldApart.find(PairKey(a, b));
    if (--held->second > 0)
        return;
    HeldApart.erase(held);
    Simulation->IncludePair(a, b, PairExclusion::Joined);
}

void JointBinding::SyncFromPhysics(World& world)
{
    if (Records.empty())
        return;
    for (const BrokenConstraint& broken : Simulation->BrokenConstraints())
    {
        const std::size_t index = IndexOf(UnpackEntity(broken.UserData));
        // A joint a game made itself may carry the same data.
        if (index == Records.size() || Records[index].Constraint != broken.Constraint)
            continue;
        Record& record = Records[index];
        Release(record);
        record.Seen.Broken = true;
        record.Seen.BreakTold = true;
        PhysicsJoint& component = *world.TryGet<PhysicsJoint>(record.Entity);
        component.Broken = true;
        component.BreakTold = true;
        BrokenLast.push_back(record.Entity);
    }
}

// A joint is solved by where its entity is saved, not by when it was last made.
void JointBinding::OrderBySaveIdentity(const World& world)
{
    struct Placing
    {
        PersistentEntityId Id;
        EntityId Entity;
        PhysicsConstraintId Constraint;
    };
    std::vector<Placing> live;
    for (const Record& record : Records)
        if (Simulation->IsConstraintValid(record.Constraint))
            live.push_back({ PersistableRefOf(world, record.Entity).Target, record.Entity, record.Constraint });
    std::ranges::sort(live, {}, [](const Placing& placing) {
        return std::tuple(!placing.Id.IsValid(), placing.Id.Value, placing.Entity);
    });
    std::vector<PhysicsConstraintId> order;
    order.reserve(live.size());
    for (const Placing& placing : live)
        order.push_back(placing.Constraint);
    Simulation->OrderConstraints(order);
}

std::optional<float> JointBinding::PositionOf(EntityId joint) const
{
    const std::size_t index = IndexOf(joint);
    if (index == Records.size() || !HasMotor(Records[index].Seen.Kind)
        || !Simulation->IsConstraintValid(Records[index].Constraint))
        return std::nullopt;
    return Simulation->GetJointPosition(Records[index].Constraint);
}

PhysicsConstraintId JointBinding::ConstraintOf(EntityId joint) const
{
    const std::size_t index = IndexOf(joint);
    return index < Records.size() ? Records[index].Constraint : PhysicsConstraintId{};
}

JointFault JointBinding::FaultOf(EntityId joint) const
{
    const std::size_t index = IndexOf(joint);
    return index < Records.size() ? Records[index].Fault : JointFault::None;
}

std::size_t JointBinding::IndexOf(EntityId joint) const
{
    const auto at = std::ranges::lower_bound(Records, joint, {}, &Record::Entity);
    return at != Records.end() && at->Entity == joint ? static_cast<std::size_t>(at - Records.begin()) : Records.size();
}
